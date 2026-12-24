#include "station.h"
#include "k151_net.h"
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_wifi.h"
#include "sdkconfig.h"

#if CONFIG_ESP_WIFI_NVS_ENABLED || CONFIG_ESP_PHY_CALIBRATION_AND_DATA_STORAGE || CONFIG_ESP_PHY_INIT_DATA_IN_PARTITION
#error "K151 requires RAM-only WiFi and PHY calibration"
#endif

enum { STARTING=100, IDLE=200, JOINING=300, LINK=400, ONLINE=500 };
static atomic_int state;
static atomic_bool scan_ready, clock_ready;
static esp_netif_t *sta;
static bool scanning, initialized;

bool station_clock_ready(void) {
    return atomic_load(&clock_ready);
}

static void on_sync(struct timeval *now) {
    atomic_store(&clock_ready, now->tv_sec >= 1735689600);
}

static void on_event(void *arg, esp_event_base_t base, int32_t id, void *payload) {
    if (base == WIFI_EVENT) {
        switch (id) {
        case WIFI_EVENT_STA_START:
        case WIFI_EVENT_STA_DISCONNECTED:
            atomic_store(&state, IDLE);
            break;
        case WIFI_EVENT_STA_CONNECTED:
            atomic_store(&state, LINK);
            break;
        case WIFI_EVENT_SCAN_DONE:
            atomic_store(&scan_ready, true);
            break;
        case WIFI_EVENT_STA_STOP:
            atomic_store(&state, 0);
            break;
        default: break;
        }
    } else if (id == IP_EVENT_STA_GOT_IP && ((ip_event_got_ip_t *)payload)->esp_netif == sta) {
        atomic_store(&state, ONLINE);
        esp_netif_sntp_start();
    } else if (id == IP_EVENT_STA_LOST_IP) {
        int old = ONLINE;
        atomic_compare_exchange_strong(&state, &old, LINK);
    }
}

esp_err_t k151_station_start(void) {
    if (initialized) return ESP_OK;
    esp_err_t rc = esp_event_loop_create_default();
    if (rc != ESP_OK) return rc;
    esp_log_level_set("wifi", ESP_LOG_NONE);
    esp_log_level_set("esp_netif_handlers", ESP_LOG_NONE);
    sta = esp_netif_create_default_wifi_sta();
    wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
    config.nvs_enable = 0;
    esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    sntp.start = false;
    sntp.sync_cb = on_sync;
    if (!sta) { rc = ESP_ERR_NO_MEM; goto loop; }
    if ((rc = esp_wifi_init(&config))) goto netif;
    if ((rc = esp_wifi_set_storage(WIFI_STORAGE_RAM)) ||
        (rc = esp_wifi_set_mode(WIFI_MODE_STA)) ||
        (rc = esp_event_handler_register(WIFI_EVENT,ESP_EVENT_ANY_ID,on_event,NULL))) goto driver;
    if ((rc = esp_event_handler_register(IP_EVENT,ESP_EVENT_ANY_ID,on_event,NULL))) goto wifi;
    if ((rc = esp_netif_sntp_init(&sntp))) goto ip;
    atomic_store(&state,STARTING);
    rc = esp_wifi_start();
    if (rc == ESP_OK) {
        initialized = true;
        return ESP_OK;
    }
    atomic_store(&state,0);
    esp_netif_sntp_deinit();
ip:
    esp_event_handler_unregister(IP_EVENT,ESP_EVENT_ANY_ID,on_event);
wifi:
    esp_event_handler_unregister(WIFI_EVENT,ESP_EVENT_ANY_ID,on_event);
driver:
    esp_wifi_deinit();
netif:
    esp_netif_destroy_default_wifi(sta);
    sta = NULL;
loop:
    esp_event_loop_delete_default();
    return rc;
}

static JSValue mac(JSContext *ctx, const uint8_t *bytes) {
    char text[18];
    snprintf(text,sizeof text,"%02X:%02X:%02X:%02X:%02X:%02X",
        bytes[0],bytes[1],bytes[2],bytes[3],bytes[4],bytes[5]);
    return JS_NewString(ctx,text);
}

static JSValue describe(JSContext *ctx, const wifi_ap_record_t *ap) {
    JSValue value = JS_NewObject(ctx);
    if (JS_IsException(value)) return value;
    JS_SetPropertyStr(ctx,value,"SSID",JS_NewStringLen(ctx,(const char *)ap->ssid,
        strnlen((const char *)ap->ssid,32)));
    JS_SetPropertyStr(ctx,value,"BSSID",mac(ctx,ap->bssid));
    JS_SetPropertyStr(ctx,value,"RSSI",JS_NewInt32(ctx,ap->rssi));
    JS_SetPropertyStr(ctx,value,"channel",JS_NewInt32(ctx,ap->primary));
    const char *security;
    switch (ap->authmode) {
    case WIFI_AUTH_OPEN: security="open"; break;
    case WIFI_AUTH_WEP: security="WEP"; break;
    case WIFI_AUTH_WPA_PSK: security="WPA"; break;
    case WIFI_AUTH_WPA2_PSK: security="WPA2"; break;
    case WIFI_AUTH_WPA_WPA2_PSK: security="WPA/WPA2"; break;
    case WIFI_AUTH_WPA3_PSK: security="WPA3"; break;
    case WIFI_AUTH_WPA2_WPA3_PSK: security="WPA2/WPA3"; break;
    default: security="other";
    }
    JS_SetPropertyStr(ctx,value,"security",JS_NewString(ctx,security));
    return value;
}

static JSValue info(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    if (!initialized) return JS_ThrowInternalError(ctx,"station inactive");
    wifi_ap_record_t ap;
    JSValue value = esp_wifi_sta_get_ap_info(&ap) == ESP_OK ? describe(ctx,&ap) : JS_NewObject(ctx);
    if (JS_IsException(value)) return value;
    uint8_t bytes[6];
    if (esp_wifi_get_mac(WIFI_IF_STA,bytes) == ESP_OK)
        JS_SetPropertyStr(ctx,value,"MAC",mac(ctx,bytes));
    esp_netif_ip_info_t ip;
    if (atomic_load(&state) == ONLINE && esp_netif_get_ip_info(sta,&ip) == ESP_OK && ip.ip.addr) {
        char address[16];
        snprintf(address,sizeof address,IPSTR,IP2STR(&ip.ip));
        JS_SetPropertyStr(ctx,value,"address",JS_NewString(ctx,address));
    }
    return value;
}

static JSValue status(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    if (argc && JS_ToBool(ctx,argv[0]) && k151_station_start() != ESP_OK)
        return JS_ThrowInternalError(ctx,"station initialization failed");
    return JS_NewInt32(ctx,atomic_load(&state));
}

static JSValue scan(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    if (argc) {
        uint32_t channel;
        if (JS_ToUint32(ctx,&channel,argv[0]) || channel > 14)
            return JS_ThrowRangeError(ctx,"invalid WiFi channel");
        if (scanning || !initialized) return JS_ThrowInternalError(ctx,"station busy");
        atomic_store(&scan_ready,false);
        wifi_scan_config_t cfg = {.scan_type=WIFI_SCAN_TYPE_PASSIVE,.channel=channel};
        if (esp_wifi_scan_start(&cfg,false) != ESP_OK)
            return JS_ThrowInternalError(ctx,"scan failed");
        scanning = true;
        return JS_UNDEFINED;
    }
    if (!scanning || !atomic_exchange(&scan_ready,false)) return JS_UNDEFINED;
    scanning = false;
    static wifi_ap_record_t records[16];
    uint16_t count = 16;
    if (esp_wifi_scan_get_ap_records(&count,records) != ESP_OK) {
        esp_wifi_clear_ap_list();
        return JS_ThrowInternalError(ctx,"scan results unavailable");
    }
    JSValue result = JS_NewArray(ctx);
    if (JS_IsException(result)) return result;
    for (int i = 0; i < count; i++)
        JS_SetPropertyUint32(ctx,result,i,describe(ctx,&records[i]));
    memset(records,0,sizeof records);
    return result;
}

int k151_station_state(void) {
    return atomic_load(&state);
}

static esp_err_t configure(wifi_config_t *config) {
    config->sta.sae_pwe_h2e = WPA3_SAE_PWE_BOTH;
    esp_err_t rc = esp_wifi_set_config(WIFI_IF_STA, config);
    volatile uint8_t *p = (volatile uint8_t *)config;
    for (size_t i=0; i<sizeof *config; ++i) p[i] = 0;
    if (rc != ESP_OK) return rc;
    atomic_store(&state,JOINING);
    rc = esp_wifi_connect();
    if (rc != ESP_OK) atomic_store(&state,IDLE);
    return rc;
}

esp_err_t k151_station_join(const uint8_t *ssid, size_t ssid_len,
                            const uint8_t *key, size_t key_len) {
    if (!initialized || atomic_load(&state) != IDLE || scanning) return ESP_ERR_INVALID_STATE;
    if (!ssid || !ssid_len || ssid_len > 32 || memchr(ssid,0,ssid_len) ||
        !key || key_len < 8 || key_len > 63 || memchr(key,0,key_len)) return ESP_ERR_INVALID_ARG;
    wifi_config_t config = {0};
    memcpy(config.sta.ssid,ssid,ssid_len);
    memcpy(config.sta.password,key,key_len);
    config.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    return configure(&config);
}

static JSValue join(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    if (!initialized) return JS_ThrowInternalError(ctx,"station inactive");
    if (!argc) {
        if (atomic_load(&state) > IDLE && esp_wifi_disconnect() != ESP_OK)
            return JS_ThrowInternalError(ctx,"disconnect failed");
        return JS_UNDEFINED;
    }
    if (argc != 4 || atomic_load(&state) != IDLE || scanning)
        return JS_ThrowInternalError(ctx,"station busy");
    wifi_config_t config = {0};
    uint32_t channel;
    if (JS_ToUint32(ctx,&channel,argv[2]) || channel > 14)
        return JS_ThrowRangeError(ctx,"invalid WiFi channel");
    config.sta.channel = channel;
    if (!JS_IsNull(argv[3])) {
        size_t n;
        uint8_t *bytes = JS_GetArrayBuffer(ctx,&n,argv[3]);
        if (!bytes) return JS_EXCEPTION;
        if (n != 6) return JS_ThrowRangeError(ctx,"invalid BSSID");
        memcpy(config.sta.bssid,bytes,6);
        config.sta.bssid_set = true;
    }
    size_t length;
    const char *ssid = JS_ToCStringLen(ctx,&length,argv[0]);
    if (!ssid) return JS_EXCEPTION;
    bool valid = length && length <= 32 && strlen(ssid) == length;
    if (valid) memcpy(config.sta.ssid,ssid,length);
    JS_FreeCString(ctx,ssid);
    if (!valid) return JS_ThrowRangeError(ctx,"invalid SSID");
    const char *password = JS_ToCStringLen(ctx,&length,argv[1]);
    if (!password) return JS_EXCEPTION;
    valid = (!length || (length >= 8 && length <= 63)) && strlen(password) == length;
    if (valid) memcpy(config.sta.password,password,length);
    JS_FreeCString(ctx,password);
    if (!valid) return JS_ThrowRangeError(ctx,"invalid WiFi password length");
    config.sta.threshold.authmode = length ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    if (configure(&config) != ESP_OK)
        return JS_ThrowInternalError(ctx,"connect failed");
    return JS_UNDEFINED;
}

void station_install(JSContext *ctx) {
    JSValue g = JS_GetGlobalObject(ctx);
    JS_DefinePropertyValueStr(ctx,g,"__stationState",JS_NewCFunction(ctx,status,"state",1),0);
    JS_DefinePropertyValueStr(ctx,g,"__stationInfo",JS_NewCFunction(ctx,info,"info",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__stationScan",JS_NewCFunction(ctx,scan,"scan",1),0);
    JS_DefinePropertyValueStr(ctx,g,"__stationJoin",JS_NewCFunction(ctx,join,"connect",4),0);
    JS_FreeValue(ctx,g);
}
