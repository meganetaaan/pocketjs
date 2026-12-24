#include "k151_net.h"
#include "transport.h"
#include "station.h"
#include "quickjs.h"
#include "esp_log.h"
#include <string.h>

static JSContext *guest;

#ifdef K151_VOICE_HIL
#include <time.h>

// App task only. Retain the last generation through close so onDone and
// socket errors can both report the actual stage reached by this request.
static struct {
    uint32_t id, wire;
    bool dns, tls;
} probe;

static JSValue https_progress(JSContext *ctx, JSValueConst self, int count, JSValueConst *args) {
    JSValue state = JS_NewObject(ctx);
    if (JS_IsException(state)) return state;
    JS_SetPropertyStr(ctx,state,"id",JS_NewUint32(ctx,probe.id));
    JS_SetPropertyStr(ctx,state,"clock",JS_NewBool(ctx,station_clock_ready() && time(NULL) >= 1735689600));
    JS_SetPropertyStr(ctx,state,"dns",JS_NewBool(ctx,probe.dns));
    JS_SetPropertyStr(ctx,state,"tls",JS_NewBool(ctx,probe.tls));
    JS_SetPropertyStr(ctx,state,"wire",JS_NewUint32(ctx,probe.wire));
    return state;
}
#endif

static bool integer(JSContext *ctx, JSValueConst value, uint32_t *out) {
    double n;
    if (!JS_IsNumber(value) || JS_ToFloat64(ctx, &n, value) || !(n > 0 && n <= UINT32_MAX)
        || n != (uint32_t)n) return false;
    *out = (uint32_t)n;
    return true;
}

static JSValue open_socket(JSContext *ctx, JSValueConst self, int count, JSValueConst *args) {
    uint32_t port, timeout;
    if (count != 4 || !integer(ctx,args[0],&port) || port > 65535 ||
        !integer(ctx,args[2],&timeout) || timeout > 120000)
        return JS_ThrowRangeError(ctx,"invalid port or timeout");
    const char *name = NULL;
    if (!JS_IsNull(args[1])) {
        size_t length;
        if (!JS_IsString(args[1])) return JS_ThrowTypeError(ctx,"hostname required");
        name = JS_ToCStringLen(ctx,&length,args[1]);
        if (!name) return JS_EXCEPTION;
        if (!length || length >= NAME_CAPACITY || strlen(name) != length) {
            JS_FreeCString(ctx,name);
            return JS_ThrowRangeError(ctx,"invalid hostname");
        }
    }
    size_t length;
    const char *address = JS_ToCStringLen(ctx,&length,args[3]);
    if (!address || !length || length >= NAME_CAPACITY || strlen(address) != length) {
        if (name) JS_FreeCString(ctx,name);
        if (!address) return JS_EXCEPTION;
        JS_FreeCString(ctx,address);
        return JS_ThrowRangeError(ctx,"invalid destination");
    }
    uint32_t id = net_open((uint16_t)port,name,timeout,address);
#ifdef K151_VOICE_HIL
    if (id && port == 443 && name && !strcmp(name,"example.com") && !strcmp(address,name)) {
        memset(&probe,0,sizeof probe);
        probe.id = id;
    }
#endif
    JS_FreeCString(ctx,address);
    if (name) JS_FreeCString(ctx,name);
    return id ? JS_NewUint32(ctx,id) : JS_ThrowRangeError(ctx,"network busy or unavailable");
}

static JSValue poll_socket(JSContext *ctx, JSValueConst self, int count, JSValueConst *args) {
    static const char *states[] = {"opening","open","error","eof"};
    uint32_t id;
    snapshot s;
    if (count < 1 || !integer(ctx,args[0],&id) ||
        !net_poll(id,count < 2 || JS_ToBool(ctx,args[1]),&s))
        return JS_ThrowSyntaxError(ctx,"closed socket");
#ifdef K151_VOICE_HIL
    if (id == probe.id) {
        // dial() publishes an IPv4 address only after successful name lookup.
        // exchange() is entered only after the verified TLS handshake.
        if (s.address[0]) probe.dns = true;
        if (s.state == CONNECTED || s.state == ENDED || s.size) probe.tls = true;
        probe.wire += s.size;
        if (probe.wire > 8192) {
            net_cancel(id);
            return JS_ThrowRangeError(ctx,"HTTPS response too large");
        }
    }
#endif
    JSValue result = JS_NewObject(ctx);
    if (JS_IsException(result)) return result;
    JS_SetPropertyStr(ctx,result,"state",JS_NewString(ctx,states[s.state]));
    JS_SetPropertyStr(ctx,result,"writable",JS_NewUint32(ctx,s.credit));
    JS_SetPropertyStr(ctx,result,"error",JS_NewInt32(ctx,s.error));
    JS_SetPropertyStr(ctx,result,"address",JS_NewString(ctx,s.address));
    if (s.size)
        JS_SetPropertyStr(ctx,result,"data",JS_NewArrayBufferCopy(ctx,s.data,s.size));
    return result;
}

static JSValue write_socket(JSContext *ctx, JSValueConst self, int count, JSValueConst *args) {
    uint32_t id;
    if (count != 2 || !integer(ctx,args[0],&id)) return JS_ThrowSyntaxError(ctx,"closed socket");
    size_t length;
    uint8_t *data = JS_GetArrayBuffer(ctx,&length,args[1]);
    if (!data) return JS_EXCEPTION;
    int credit = net_write(id,data,length);
    return credit < 0 ? JS_ThrowRangeError(ctx,"write exceeds credit") : JS_NewInt32(ctx,credit);
}

static JSValue close_socket(JSContext *ctx, JSValueConst self, int count, JSValueConst *args) {
    uint32_t id;
    if (count == 1 && integer(ctx,args[0],&id)) net_cancel(id);
    return JS_UNDEFINED;
}

void k151_net_install(void *context, JSContext *ctx) {
    guest = ctx;
    station_install(ctx);
    JSValue g = JS_GetGlobalObject(ctx);
#ifdef K151_VOICE_HIL
    JS_DefinePropertyValueStr(ctx,g,"__k151Https",JS_NewCFunction(ctx,https_progress,"https",0),0);
#endif
    JS_DefinePropertyValueStr(ctx,g,"__k151Open",JS_NewCFunction(ctx,open_socket,"open",4),0);
    JS_DefinePropertyValueStr(ctx,g,"__k151Poll",JS_NewCFunction(ctx,poll_socket,"poll",2),0);
    JS_DefinePropertyValueStr(ctx,g,"__k151Write",JS_NewCFunction(ctx,write_socket,"write",2),0);
    JS_DefinePropertyValueStr(ctx,g,"__k151Close",JS_NewCFunction(ctx,close_socket,"close",1),0);
    JS_FreeValue(ctx,g);
}

// Only the PocketJS app task enters this context, which lives for this boot.
void k151_net_dispatch(void *context) {
    JSContext *ctx = guest;
    if (!ctx) return;
    JSValue g = JS_GetGlobalObject(ctx);
    const char *dispatchers[] = {"__stationDispatch","__k151Dispatch"};
    static unsigned turn;
    unsigned i = turn++ % 2;
    {
        JSValue fn = JS_GetPropertyStr(ctx,g,dispatchers[i]);
        if (JS_IsFunction(ctx,fn)) {
            JSValue single = JS_TRUE;
            JSValue result = JS_Call(ctx,fn,g,i,&single);
            if (JS_IsException(result)) {
                JSValue error = JS_GetException(ctx);
                ESP_LOGE("k151_net","exception in network callback");
                JS_FreeValue(ctx,error);
            }
            JS_FreeValue(ctx,result);
        }
        JS_FreeValue(ctx,fn);
    }
    JS_FreeValue(ctx,g);
}
