#include "cores3.h"
#include "cores3_sensor.h"
#include "quickjs.h"
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    uint8_t address;
    unsigned hz;
    atomic_bool taken;
    i2c_master_dev_handle_t device;
} endpoint;

static endpoint sensors[] = {
    {.address = 0x69, .hz = 400000}, // BMI270 CHIP_ID
    {.address = 0x68, .hz = 100000}, // Si12T OUTPUT1
};

typedef struct {
    endpoint *sensor;
    unsigned timeout;
    uint8_t selector;
    bool selected, read_only;
} lease;

static void release(lease *owner)
{
    endpoint *s = owner->sensor;
    if (!s) return;
    owner->sensor = NULL;
    // IDF 6.1 can reject removal while another address is active. In that
    // case keep this single fixed-speed handle in its slot for the next open.
    if (i2c_master_bus_rm_device(s->device) == ESP_OK) s->device = NULL;
    atomic_store(&s->taken, false);
}

static void finalize(void *opaque)
{
    release(opaque);
    free(opaque);
}

static JSValue transaction(JSContext *ctx, JSValueConst receiver, int argc,
                           JSValueConst *argv, int magic, void *opaque)
{
    (void)receiver;
    (void)magic;
    lease *owner = opaque;
    if (argc == 0) {
        release(owner);
        return JS_UNDEFINED;
    }
    endpoint *s = owner->sensor;
    if (!s) return JS_ThrowSyntaxError(ctx, "closed I2C");
    if (argc != 2 || !JS_IsNumber(argv[1]))
        return JS_ThrowTypeError(ctx, "expected buffer and read size");
    double count;
    if (JS_ToFloat64(ctx, &count, argv[1]) < 0) return JS_EXCEPTION;
    if (!(count >= 0 && count <= 32) || (unsigned)count != count)
        return JS_ThrowRangeError(ctx, "invalid read size");
    unsigned n = (unsigned)count;
    uint8_t tx[7], rx[32];
    size_t size = 0;
    if (!JS_IsNull(argv[0])) {
        uint8_t *source = JS_GetArrayBuffer(ctx, &size, argv[0]);
        if (!source) return JS_EXCEPTION;
        if (!size || size > sizeof tx) return JS_ThrowRangeError(ctx, "invalid write size");
        memcpy(tx, source, size);
    }
    esp_err_t err;
    if (n) {
        if (size > 1 || (!size && !owner->selected) ||
            !cores3_readable(s->address, size ? tx[0] : owner->selector, n))
            return JS_ThrowRangeError(ctx, "invalid read window");
        owner->selected = false;
        err = size ? i2c_master_transmit_receive(s->device, tx, size, rx, n, owner->timeout)
                   : i2c_master_receive(s->device, rx, n, owner->timeout);
    } else {
        if (!size || (owner->read_only && size!=1) || !cores3_writable(s->address, tx, size))
            return JS_ThrowRangeError(ctx, "invalid sensor write");
        err = i2c_master_transmit(s->device, tx, size, owner->timeout);
        owner->selected = err == ESP_OK && size == 1;
        owner->selector = tx[0];
    }
    if (err != ESP_OK)
        return JS_ThrowPlainError(ctx, "I2C 0x%02x: %s", (unsigned)s->address,
                                  esp_err_to_name(err));
    return n ? JS_NewArrayBufferCopy(ctx, rx, n) : JS_UNDEFINED;
}

static JSValue open_sensor(JSContext *ctx, JSValueConst receiver,
                           int argc, JSValueConst *argv, int read_only)
{
    (void)receiver;
    double address, hz, timeout;
    if (argc != 3 || !JS_IsNumber(argv[2]) || !JS_IsNumber(argv[0]) || !JS_IsNumber(argv[1]))
        return JS_ThrowTypeError(ctx, "expected address and clock rate");
    if (JS_ToFloat64(ctx, &address, argv[0]) < 0 ||
        JS_ToFloat64(ctx, &hz, argv[1]) < 0) return JS_EXCEPTION;
    if (JS_ToFloat64(ctx, &timeout, argv[2]) < 0) return JS_EXCEPTION;
    if (!(timeout >= 1 && timeout <= 100) || (unsigned)timeout != timeout)
        return JS_ThrowRangeError(ctx, "invalid I2C timeout");
    endpoint *s = NULL;
    for (size_t i = 0; i < sizeof sensors / sizeof sensors[0]; ++i) {
        if (address == sensors[i].address && hz == sensors[i].hz) s = &sensors[i];
    }
    if (!s || (read_only && address != 0x68)) return JS_ThrowRangeError(ctx, "unsupported I2C endpoint or clock rate");
    i2c_master_bus_handle_t bus = cores3_bus();
    if (!bus) return JS_ThrowPlainError(ctx, "I2C1 unavailable");
    lease *owner = calloc(1, sizeof *owner);
    if (!owner) return JS_ThrowOutOfMemory(ctx);
    JSValue handle = JS_NewCClosure(ctx, transaction, NULL, finalize, 0, 0, owner);
    if (JS_IsException(handle)) {
        free(owner);
        return handle;
    }
    if (atomic_exchange(&s->taken, true)) {
        JS_FreeValue(ctx, handle);
        return JS_ThrowRangeError(ctx, "I2C address in use");
    }
    if (!s->device) {
        i2c_device_config_t config = {
            .dev_addr_length = I2C_ADDR_BIT_LEN_7,
            .device_address = s->address,
            .scl_speed_hz = s->hz,
        };
        esp_err_t err = i2c_master_bus_add_device(bus, &config, &s->device);
        if (err != ESP_OK) {
            atomic_store(&s->taken, false);
            JS_FreeValue(ctx, handle);
            return JS_ThrowPlainError(ctx, "add I2C device: %s", esp_err_to_name(err));
        }
    }
    owner->read_only = read_only;
    owner->timeout = (unsigned)timeout;
    owner->sensor = s;
    return handle;
}

static void expose_bus(JSContext *ctx, int read_only)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JSValue open = JS_NewCFunctionMagic(ctx, open_sensor, "__bus", 3, JS_CFUNC_generic_magic, read_only);
    if (!JS_IsException(open))
        JS_DefinePropertyValueStr(ctx, global, "__bus", open, 0);
    JS_FreeValue(ctx, global);
}

void install_bus(JSContext *ctx) { expose_bus(ctx, 0); }
void install_worker_bus(JSContext *ctx) { expose_bus(ctx, 1); }
