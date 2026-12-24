#include "k151_audio.h"
#include "codec.h"
#include "driver/i2s_std.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_rom_gpio.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "soc/gpio_reg.h"
#include "soc/gpio_sig_map.h"
#include "quickjs.h"
#include <inttypes.h>
#include <string.h>
#ifdef K151_VOICE_HIL
#include <stdatomic.h>
#ifdef K151_AUDIO_DEMO
#error "Voice HIL cannot share the internal loopback build"
#endif
extern bool k151_voice_armed(void);
#endif

#define TAG "k151_audio"
enum { FRAMES = 240, PCM_BYTES = FRAMES * 4 };
#define CAP (PCM_BYTES * 32)
#ifdef K151_VOICE_HIL
enum { VOICE_BYTES = 48000 * 4 };
typedef struct {
    uint64_t energy;
    unsigned bytes, played, peak, clip, under, over;
    bool drained, muted, cleanup, timeout;
} VoiceStats;
static VoiceStats voice_result;
static bool voice_running, voice_done;
static DRAM_ATTR atomic_uint tx_complete;
static bool IRAM_ATTR voice_sent(i2s_chan_handle_t c, i2s_event_data_t *e, void *arg)
{
    if (e->size == PCM_BYTES)
        atomic_fetch_add_explicit(&tx_complete,1,memory_order_relaxed);
    return false;
}

static void clear_voice(void *ptr, size_t n) {
    volatile uint8_t *p = ptr;
    while (n--) *p++ = 0;
}
#endif
typedef struct {
    uint8_t *data;
    unsigned first, count;
} Ring;
static Ring in, out;
static SemaphoreHandle_t mutex;
static unsigned gain = 65536;
static void put(Ring *r, const void *data, unsigned n)
{
    unsigned pos = (r->first + r->count) % CAP;
    unsigned take = n < CAP-pos ? n : CAP-pos;
    memcpy(r->data+pos, data, take);
    memcpy(r->data, (const uint8_t *)data+take, n-take);
    r->count += n;
}
static void get(Ring *r, void *data, unsigned n)
{
    unsigned take = n < CAP-r->first ? n : CAP-r->first;
    memcpy(data, r->data+r->first, take);
    memcpy((uint8_t *)data+take, r->data, n-take);
    r->count -= n;
    r->first = (r->first+n)%CAP;
}
static JSContext *guest;
static TaskHandle_t owner;
// Single pending readiness record. All access, including cancellation,
// is serialized with the ring mutation that makes it valid.
static QueueHandle_t ready_queue;
static unsigned posted, merged, cancelled, delivered, latency;
static unsigned directions;
#ifdef K151_AUDIO_DEMO
// All metrics are app-task owned. The oldest unserved block represents
// coalesced readiness. Log even the final partial measurement window.
static struct {
    int64_t opened, pending;
    unsigned bins[162], first, initial, worst, callbacks, callback_peak, n;
    uint64_t total;
} timing;
static unsigned percentile(unsigned pct) {
    unsigned sum = 0;
    for (unsigned i=0; i<162; ++i) {
        sum += timing.bins[i];
        if (sum*100 >= pct*timing.n) return i;
    }
    return 161;
}
static void measure_ready(int64_t stamp) {
    int64_t now = esp_timer_get_time();
    unsigned age = now - stamp;
    timing.pending = stamp;
    if (!timing.first) {
        timing.first = now - timing.opened;
        timing.initial = age;
        return;
    }
    ++timing.n;
    unsigned ms = (age + 999) / 1000;
    ++timing.bins[ms>161 ? 161 : ms];
    timing.total += age;
    if (age > timing.worst) timing.worst = age;
}
static void report_ready(unsigned id) {
    ESP_LOGI(TAG,"timing=%u start_us=%u first_us=%u steady=%u mean_us=%u p95_ms=%u p99_ms=%u peak_us=%u callbacks=%u callback_us=%u",
        id,timing.first,timing.initial,timing.n,
        timing.n ? (unsigned)(timing.total/timing.n) : 0,
        percentile(95),percentile(99),timing.worst,timing.callbacks,timing.callback_peak);
}
#endif
static void cancel_ready(bool input) {
    directions &= ~(input ? 1u : 2u);
    if (directions) return;
    int64_t stamp;
    if (ready_queue && xQueueReceive(ready_queue, &stamp, 0)) ++cancelled;
}

bool k151_audio_wait(unsigned ticks) {
    int64_t stamp;
    return ready_queue && xQueuePeek(ready_queue, &stamp, ticks);
}

static struct {
    bool proof;
    bool reading, writing, failed, input, output;
    unsigned session, input_epoch;
} bridge;


static void pump(void *arg);

static JSValue reserve(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (argc != 2 || !JS_IsBool(argv[0]) || !JS_IsBool(argv[1]))
        return JS_ThrowTypeError(ctx, "expected input and open flags");
    bool input = JS_ToBool(ctx, argv[0]);
    bool open = JS_ToBool(ctx, argv[1]);
#ifdef K151_VOICE_HIL
    if (open && !k151_voice_armed()) return JS_ThrowInternalError(ctx,"voice not armed");
#endif
    if (!mutex) mutex = xSemaphoreCreateMutex();
    if (!in.data) in.data = heap_caps_malloc(2*CAP, MALLOC_CAP_SPIRAM);
    if (!mutex || !in.data) return JS_ThrowInternalError(ctx,"ring allocation");
    if (!out.data) out.data = in.data + CAP;
    // Only the JS owner creates this task. It sleeps without channels while idle.
    if (open && !owner && xTaskCreatePinnedToCore(pump, TAG, 6144, NULL, 6, &owner, 0) != pdPASS)
        return JS_ThrowInternalError(ctx, "audio task allocation failed");
    xSemaphoreTake(mutex, portMAX_DELAY);
    bool was_active = bridge.input || bridge.output;
    bool *slot = input ? &bridge.input : &bridge.output;
    bool busy = open && (*slot || bridge.failed);
#ifdef K151_VOICE_HIL
    if (open && !was_active) {
        busy = busy || voice_running;
        if (!busy) {
            voice_result = (VoiceStats){0};
            voice_done = false;
        }
    }
#endif
    if (!busy) {
        cancel_ready(input);
        *slot = open;
        if (!input && open) gain = 65536;
        if (!open) {
            if (input) {
                bridge.reading = false; in.count = 0;
                ++bridge.input_epoch;
            } else {
                bridge.writing = false;
                out.count = 0;
            }
            if (was_active && !bridge.input && !bridge.output) {
#ifdef K151_VOICE_HIL
                clear_voice(in.data,2*CAP);
                if (!voice_running && !voice_done) {
                    voice_result.cleanup = true;
                    voice_done = true;
                }
#endif
                ++bridge.session;
                bridge.failed = false;
            }
        }
    }
    xSemaphoreGive(mutex);
    if (busy) return JS_ThrowRangeError(ctx, "audio unavailable");
#ifdef K151_AUDIO_DEMO
    if (open && !was_active) {
        memset(&timing,0,sizeof timing);
        timing.opened = esp_timer_get_time();
    }
    if (!open && was_active && !bridge.input && !bridge.output)
        report_ready(bridge.session);
#endif
    if (open && !was_active) xTaskNotifyGive(owner);
    return JS_UNDEFINED;
}

static JSValue enable(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
{
    if (argc != 3 || !JS_IsBool(argv[0]) || !JS_IsBool(argv[1]) || !JS_IsBool(argv[2]))
        return JS_ThrowTypeError(ctx, "expected input, enable and flush flags");
    bool input = JS_ToBool(ctx, argv[0]);
    bool on = JS_ToBool(ctx, argv[1]);
    bool flush = JS_ToBool(ctx, argv[2]);
    xSemaphoreTake(mutex, portMAX_DELAY);
    bool reserved = input ? bridge.input : bridge.output;
    bool failed = bridge.failed && on;
    if (reserved && !failed) {
        if (!on || flush) cancel_ready(input);
        if (input) {
            if (on != bridge.reading || flush) ++bridge.input_epoch;
            bridge.reading = on;
            if (flush) in.count = 0;
        } else {
            bridge.writing = on;
            if (flush) out.count = 0;
        }
    }
    xSemaphoreGive(mutex);
    if (!reserved) return JS_ThrowSyntaxError(ctx, "audio closed");
    if (failed) return JS_ThrowInternalError(ctx, "audio DMA failed");
    return JS_UNDEFINED;
}

#define FUNC(fn) static JSValue fn(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv)
FUNC(available)
{
    if (!mutex) return JS_NewInt32(ctx,0);
    xSemaphoreTake(mutex,portMAX_DELAY);
    int n = bridge.failed ? -1 : in.count;
    xSemaphoreGive(mutex);
    if (n<0) return JS_ThrowInternalError(ctx,"audio DMA failed");
    return JS_NewInt32(ctx,n);
}
FUNC(ready)
{
    if (!mutex) return JS_NewInt32(ctx,0);
    xSemaphoreTake(mutex,portMAX_DELAY);
    int n = bridge.failed ? -1 : CAP-out.count;
    xSemaphoreGive(mutex);
    if (n<0) return JS_ThrowInternalError(ctx,"audio DMA failed");
    return JS_NewInt32(ctx,n);
}
FUNC(pull)
{
    int32_t n;
    if (!mutex || argc!=1 || JS_ToInt32(ctx,&n,argv[0]) || n<=0 || n>CAP || n%4)
        return JS_ThrowRangeError(ctx,"read length");
    uint8_t *p = heap_caps_malloc(n,MALLOC_CAP_SPIRAM);
    if (!p) return JS_ThrowOutOfMemory(ctx);
    xSemaphoreTake(mutex,portMAX_DELAY);
    bool ok = !bridge.failed && !bridge.proof && bridge.input && n<=in.count;
    if (ok) get(&in,p,n);
    xSemaphoreGive(mutex);
    JSValue v = ok ? JS_NewArrayBufferCopy(ctx,p,n) : JS_ThrowRangeError(ctx,"empty");
#ifdef K151_VOICE_HIL
    clear_voice(p,n);
#endif
    free(p);
    return v;
}
FUNC(push)
{
    size_t n;
    uint8_t *p = argc==1 ? JS_GetArrayBuffer(ctx,&n,argv[0]) : NULL;
    if (!mutex || !p || !n || n%4) return JS_ThrowRangeError(ctx,"write length");
    xSemaphoreTake(mutex,portMAX_DELAY);
    bool ok = !bridge.failed && !bridge.proof && bridge.output && n<=CAP-out.count;
    if (ok) put(&out,p,n);
    xSemaphoreGive(mutex);
    return ok ? JS_UNDEFINED : JS_ThrowRangeError(ctx,"full");
}
FUNC(volume)
{
    double v;
    if (!mutex || argc!=1 || JS_ToFloat64(ctx,&v,argv[0]) || !(v>=0 && v<=1))
        return JS_ThrowRangeError(ctx,"volume");
    xSemaphoreTake(mutex,portMAX_DELAY);
    gain = v*65536;
    xSemaphoreGive(mutex);
    return JS_UNDEFINED;
}
#ifdef K151_VOICE_HIL
FUNC(voice_status)
{
    if (!mutex) return JS_UNDEFINED;
    xSemaphoreTake(mutex,portMAX_DELAY);
    bool done = voice_done;
    VoiceStats result = voice_result;
    xSemaphoreGive(mutex);
    if (!done) return JS_UNDEFINED;
    JSValue record = JS_NewObject(ctx);
    if (JS_IsException(record)) return record;
#define REPORT(field) JS_SetPropertyStr(ctx,record,#field,JS_NewInt32(ctx,result.field))
    REPORT(bytes); REPORT(played); REPORT(peak); REPORT(clip); REPORT(under); REPORT(over);
    REPORT(drained); REPORT(muted); REPORT(cleanup); REPORT(timeout);
#undef REPORT
    JS_SetPropertyStr(ctx,record,"energy",JS_NewFloat64(ctx,(double)result.energy));
    return record;
}
#endif
#ifdef K151_AUDIO_DEMO
FUNC(proof)
{
    if (bridge.input || bridge.output || argc!=1) return JS_ThrowRangeError(ctx,"busy");
    if (mutex) xSemaphoreTake(mutex,portMAX_DELAY);
    bridge.proof = JS_ToBool(ctx,argv[0]);
    if (mutex) xSemaphoreGive(mutex);
    return JS_UNDEFINED;
}
FUNC(mark_callback) {
    if (timing.pending) {
        unsigned elapsed = esp_timer_get_time() - timing.pending;
        ++timing.callbacks;
        if (elapsed>timing.callback_peak) timing.callback_peak=elapsed;
    }
    return JS_UNDEFINED;
}
FUNC(millis) { return JS_NewFloat64(ctx,esp_timer_get_time()/1000.0); }
#endif

void k151_audio_install(void *context, JSContext *ctx)
{
    ready_queue = xQueueCreate(1, sizeof(int64_t));
    ESP_ERROR_CHECK(ready_queue ? ESP_OK : ESP_ERR_NO_MEM);
    guest = ctx;
    JSValue g = JS_GetGlobalObject(ctx);
    JS_DefinePropertyValueStr(ctx,g,"__audioReserve",JS_NewCFunction(ctx,reserve,"reserve",2),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioEnable",JS_NewCFunction(ctx,enable,"enable",3),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioReady",JS_NewCFunction(ctx,ready,"ready",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioPull",JS_NewCFunction(ctx,pull,"pull",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioPush",JS_NewCFunction(ctx,push,"push",1),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioAvailable",JS_NewCFunction(ctx,available,"available",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioVolume",JS_NewCFunction(ctx,volume,"volume",1),0);
#ifdef K151_VOICE_HIL
    JS_DefinePropertyValueStr(ctx,g,"__voiceStatus",JS_NewCFunction(ctx,voice_status,"voiceStatus",0),0);
#endif
#ifdef K151_AUDIO_DEMO
    JS_DefinePropertyValueStr(ctx,g,"__audioProof",JS_NewCFunction(ctx,proof,"proof",1),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioCallback",JS_NewCFunction(ctx,mark_callback,"mark",0),0);
    JS_DefinePropertyValueStr(ctx,g,"__audioMillis",JS_NewCFunction(ctx,millis,"millis",0),0);
#endif
    JS_FreeValue(ctx,g);
}

void k151_audio_dispatch(void *context)
{
    JSContext *ctx = guest;
    if (!ctx || !mutex) return;
    int64_t stamp;
    xSemaphoreTake(mutex, portMAX_DELAY);
    bool pending = xQueueReceive(ready_queue, &stamp, 0);
    unsigned mask = directions;
    directions = 0;
    xSemaphoreGive(mutex);
    if (!pending) return;
    unsigned delay = esp_timer_get_time() - stamp;
#ifdef K151_AUDIO_DEMO
    measure_ready(stamp);
#endif
    if (delay > latency) latency = delay;
    if (++delivered % 200 == 0) {
        xSemaphoreTake(mutex, portMAX_DELAY);
        unsigned count = posted, coalesced = merged;
        xSemaphoreGive(mutex);
        ESP_LOGI(TAG,"posted=%u merged=%u cancelled=%u delivered=%u latency_us=%u",
                 count,coalesced,cancelled,delivered,latency);
    }
    JSValue g = JS_GetGlobalObject(ctx);
    JSValue fn = JS_GetPropertyStr(ctx,g,"__audioDispatch");
    if (JS_IsFunction(ctx,fn)) {
        JSValue arg = JS_NewInt32(ctx,mask);
        JSValue result = JS_Call(ctx,fn,g,1,&arg);
        if (JS_IsException(result)) {
            JSValue error = JS_GetException(ctx);
            ESP_LOGE(TAG, "exception in audio callback");
            JS_FreeValue(ctx,error);
        }
        JS_FreeValue(ctx,result);
    }
    JS_FreeValue(ctx,fn);
    JS_FreeValue(ctx,g);
}

#ifdef K151_AUDIO_DEMO
enum { TEST_SAMPLES = 48000 * 2 * 6 };
static unsigned generated, checked, bad, gaps, zeros;
static int64_t last, longest;
static int16_t pattern(unsigned i) { return (int16_t)(1 + i*346u); }
static QueueHandle_t completed;
static volatile unsigned dropped;
static bool IRAM_ATTR sent_cb(i2s_chan_handle_t c, i2s_event_data_t *e, void *arg)
{
    BaseType_t wake = pdFALSE;
    if (e->size != PCM_BYTES || xQueueSendFromISR(completed,e->dma_buf,&wake)!=pdTRUE) dropped++;
    return wake;
}
#endif

static DRAM_ATTR volatile unsigned tx_overflow, rx_overflow;
_Static_assert(I2S1I_SD_IN_IDX == 30, "S3 matrix routing changed");

static bool IRAM_ATTR overflow(i2s_chan_handle_t channel, i2s_event_data_t *event, void *counter)
{
    (void)channel;
    (void)event;
    ++*(volatile unsigned *)counter;
    return false;
}

static void check_cleanup(esp_err_t *result, esp_err_t error)
{
    if (error != ESP_OK) {
        ESP_LOGE(TAG, "teardown error %s", esp_err_to_name(error));
        *result = error;
    }
}

static esp_err_t run(unsigned pass, unsigned session)
{
    i2s_chan_handle_t tx = NULL, rx = NULL;
    i2s_chan_config_t cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_1, I2S_ROLE_MASTER);
    cfg.dma_desc_num = 4;
    cfg.dma_frame_num = FRAMES;
    cfg.auto_clear_after_cb = true;
    i2s_std_config_t wire = {
        .clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(48000),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = {.mclk = I2S_GPIO_UNUSED, .bclk = I2S_GPIO_UNUSED,
                     .ws = I2S_GPIO_UNUSED, .dout = I2S_GPIO_UNUSED, .din = I2S_GPIO_UNUSED}
    };
    i2s_event_callbacks_t tx_cb = {.on_send_q_ovf = overflow};
    i2s_event_callbacks_t rx_cb = {.on_recv_q_ovf = overflow};
    unsigned under=0, over=0;
#ifdef K151_VOICE_HIL
    VoiceStats stats = {0};
    unsigned final_tx = 0;
    atomic_store(&tx_complete,0);
    tx_cb.on_sent = voice_sent;
#endif
#ifdef K151_AUDIO_DEMO
    tx_cb.on_sent = sent_cb;
    xSemaphoreTake(mutex,portMAX_DELAY);
    bool test = bridge.proof;
    xSemaphoreGive(mutex);
    int16_t echo[FRAMES*2];
    generated = checked = bad = gaps = zeros = dropped = 0;
    last = longest = 0;
#else
    wire.gpio_cfg.mclk = 0;
    wire.gpio_cfg.bclk = 34;
    wire.gpio_cfg.ws = 33;
    wire.gpio_cfg.dout = 13;
    wire.gpio_cfg.din = 14;
    unsigned quiet = 0, skip = 0, previous_epoch = 0;
#endif
    int16_t pcm[FRAMES * 2];
    unsigned blocks = 0;
    bool tx_on = false, rx_on = false;
    tx_overflow = rx_overflow = 0;
    esp_err_t result = i2s_new_channel(&cfg, &tx, &rx);
    if (result != ESP_OK) {
        ESP_LOGE(TAG, "I2S1 unavailable %s", esp_err_to_name(result));
        return result;
    }
#ifdef K151_AUDIO_DEMO
    completed = xQueueCreate(6,PCM_BYTES);
    if (!completed) {
        i2s_del_channel(tx);
        i2s_del_channel(rx);
        return ESP_ERR_NO_MEM;
    }
    // Keep DIN tied to the internal constant. Restore routing before releasing I2S1.
    uint32_t saved = REG_READ(GPIO_FUNC30_IN_SEL_CFG_REG);
    esp_rom_gpio_connect_in_signal(GPIO_MATRIX_CONST_ZERO_INPUT, I2S1I_SD_IN_IDX, false);
#endif
    int64_t start = esp_timer_get_time();
#define TRY(call) do { result = (call); if (result != ESP_OK) goto done; } while (0)
    TRY(i2s_channel_init_std_mode(rx, &wire));
    TRY(i2s_channel_init_std_mode(tx, &wire));
    TRY(i2s_channel_register_event_callback(tx, &tx_cb, (void *)&tx_overflow));
    TRY(i2s_channel_register_event_callback(rx, &rx_cb, (void *)&rx_overflow));
#ifdef K151_AUDIO_DEMO
    TRY(codec_open(true));
#else
    TRY(codec_open(false));
#endif
    TRY(i2s_channel_enable(rx));
    rx_on = true;
    TRY(i2s_channel_enable(tx));
    tx_on = true;
    start = esp_timer_get_time();
    for (;;) {
        xSemaphoreTake(mutex,portMAX_DELAY);
        bool current = session == bridge.session;
        unsigned epoch = bridge.input_epoch;
        bool capture = bridge.reading;
#ifdef K151_VOICE_HIL
        capture = capture && stats.bytes < VOICE_BYTES;
#endif
        xSemaphoreGive(mutex);
        if (!current) break;
#ifdef K151_VOICE_HIL
        if (esp_timer_get_time()-start > 5000000) {
            stats.timeout = true;
            result = ESP_ERR_TIMEOUT;
            break;
        }
        if (stats.played == VOICE_BYTES && atomic_load(&tx_complete)-final_tx >= cfg.dma_desc_num+1) {
            stats.drained = true;
            break;
        }
#endif
        TRY(codec_input(capture));
#ifndef K151_AUDIO_DEMO
        if (epoch != previous_epoch) {
            previous_epoch = epoch;
            skip = cfg.dma_desc_num;
        }
        if (skip) { --skip; capture = false; }
#endif
        size_t got = 0, sent = 0;
        memset(pcm, 0xa5, sizeof(pcm));
        result = i2s_channel_read(rx, pcm, sizeof(pcm), &got, 25);
        if (result != ESP_OK || got != sizeof(pcm)) {
            if (result == ESP_OK) result = ESP_ERR_INVALID_SIZE;
            break;
        }
        int16_t *source = pcm;
#ifdef K151_AUDIO_DEMO
        for (unsigned i=0; i<FRAMES*2; ++i)
            if (pcm[i]) ++zeros;
        if (xQueueReceive(completed,echo,pdMS_TO_TICKS(25)) != pdTRUE) {
            result = ESP_ERR_TIMEOUT;
            break;
        }
        source = echo;
#endif
        xSemaphoreTake(mutex,portMAX_DELAY);
        if (bridge.session!=session) {
            xSemaphoreGive(mutex);
            break;
        }
        if (capture && bridge.reading && epoch==bridge.input_epoch) {
#ifdef K151_VOICE_HIL
            stats.bytes += PCM_BYTES;
            for (unsigned i=0; i<FRAMES*2; ++i) {
                int sample = pcm[i];
                unsigned mag = sample < 0 ? -sample : sample;
                if (mag > stats.peak) stats.peak = mag;
                stats.clip += sample == INT16_MIN || sample == INT16_MAX;
                stats.energy += mag*mag;
            }
#endif
            if (in.count<=CAP-PCM_BYTES) put(&in,source,PCM_BYTES);
            else ++over;
        }
        memset(pcm,0,PCM_BYTES);
#ifdef K151_AUDIO_DEMO
        if (test) {
            if (in.count>=PCM_BYTES) {
                get(&in,echo,PCM_BYTES);
                if (checked < TEST_SAMPLES && (checked || echo[0])) {
                    int64_t now = esp_timer_get_time();
                    if (last && now-last>longest) longest = now-last;
                    last = now;
                    if (!echo[0]) ++gaps;
                    for (unsigned i=0; i<FRAMES*2; ++i)
                        if (echo[i]!=pattern(checked++)) ++bad;
                } else {
                    for (unsigned i=0; i<FRAMES*2; ++i)
                        if (echo[i]) ++bad;
                }
            }
            while (bridge.writing && bridge.reading && generated < TEST_SAMPLES && out.count < 8 * PCM_BYTES) {
                for (unsigned i=0; i<FRAMES*2; ++i) echo[i]=pattern(generated++);
                put(&out,echo,PCM_BYTES);
            }
        }
        bool consume = bridge.writing && (!test || out.count);
#else
        bool consume = bridge.writing;
#ifdef K151_VOICE_HIL
        consume = consume && !bridge.reading && stats.bytes == VOICE_BYTES && stats.played < VOICE_BYTES;
#endif
#endif
        unsigned n = 0;
        if (consume) {
            n = out.count < PCM_BYTES ? out.count : PCM_BYTES;
            if (n<PCM_BYTES) ++under;
            get(&out,pcm,n);
        }
        if (bridge.reading || bridge.writing) {
            int64_t stamp = esp_timer_get_time();
            directions |= (bridge.reading ? 1u : 0u) | (bridge.writing ? 2u : 0u);
            ++posted;
            if (!xQueueSend(ready_queue, &stamp, 0)) ++merged;
        }
        unsigned scale = gain;
        xSemaphoreGive(mutex);
#ifdef K151_VOICE_HIL
        // The whole second has been measured before any playback. Recover
        // quiet speech without exceeding the former full-scale output peak.
        if (scale > 8192) scale = 8192;
        if (consume && stats.peak) {
            unsigned ceiling = (4096u * 65536u) / stats.peak;
            scale = scale * 8u < ceiling ? scale * 8u : ceiling;
        }
        if (under || over) { result = ESP_ERR_INVALID_SIZE; break; }
#endif
        for (unsigned i=0; i<FRAMES*2; ++i) pcm[i]=(int16_t)((int32_t)pcm[i]*(int32_t)scale/65536);
#ifndef K151_AUDIO_DEMO
        bool sound = false;
        for (unsigned i=0; i<FRAMES*2; ++i) sound |= pcm[i]!=0;
        if (sound) quiet = 0;
        else if (quiet<6) ++quiet;
        if (sound || quiet==6) TRY(codec_output(sound));
#endif
        result = i2s_channel_write(tx, pcm, sizeof(pcm), &sent, 25);
        if (result != ESP_OK || sent != sizeof(pcm)) {
            if (result == ESP_OK) result = ESP_ERR_INVALID_SIZE;
            break;
        }
        ++blocks;
#ifdef K151_VOICE_HIL
        if (n && (stats.played += n) == VOICE_BYTES) final_tx = atomic_load(&tx_complete);
#endif
    }
done:
#ifdef K151_VOICE_HIL
    clear_voice(pcm,sizeof pcm);
    stats.muted = codec_output(false) == ESP_OK;
    if (!stats.muted) result = ESP_FAIL;
#endif
    if (tx_on) check_cleanup(&result, i2s_channel_disable(tx));
    if (rx_on) check_cleanup(&result, i2s_channel_disable(rx));
    check_cleanup(&result,codec_close());
#ifdef K151_AUDIO_DEMO
    REG_WRITE(GPIO_FUNC30_IN_SEL_CFG_REG, saved);
    vQueueDelete(completed);
    ESP_LOGI(TAG,"proof=%d generated=%u samples=%u bad=%u gaps=%u rx_bad=%u drop=%u max_us=%u",test,generated,checked,bad,gaps,zeros,dropped,(unsigned)longest);
#endif
    check_cleanup(&result, i2s_del_channel(tx));
    check_cleanup(&result, i2s_del_channel(rx));
#ifdef K151_VOICE_HIL
    stats.under = under + tx_overflow;
    stats.over = over + rx_overflow;
    stats.cleanup = result == ESP_OK;
    xSemaphoreTake(mutex,portMAX_DELAY);
    voice_result = stats;
    xSemaphoreGive(mutex);
#endif
    ESP_LOGI(TAG,"pass=%u blocks=%u under=%u over=%u tx_ovf=%u rx_ovf=%u us=%u status=%s",
        pass,blocks,under,over,tx_overflow,rx_overflow,(unsigned)(esp_timer_get_time()-start),esp_err_to_name(result));
    return result;
#undef TRY
}

// Session changes invalidate the previous DMA run even on immediate re-open.
// A notification received during teardown remains pending for the next run.
static void pump(void *arg)
{
    unsigned pass = 0;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        xSemaphoreTake(mutex, portMAX_DELAY);
        bool requested = (bridge.input || bridge.output) && !bridge.failed;
        unsigned session = bridge.session;
#ifdef K151_VOICE_HIL
        if (requested) voice_running = true;
#endif
        xSemaphoreGive(mutex);
        if (!requested) continue;
        esp_err_t result = run(++pass, session);
#ifdef K151_VOICE_HIL
        xSemaphoreTake(mutex,portMAX_DELAY);
        voice_running = false;
        voice_done = true;
        xSemaphoreGive(mutex);
#endif
        if (result != ESP_OK) {
            xSemaphoreTake(mutex, portMAX_DELAY);
            if (bridge.session == session) {
                bridge.failed = true;
                directions |= (bridge.input ? 1u : 0u) | (bridge.output ? 2u : 0u);
                int64_t stamp = esp_timer_get_time();
                xQueueSend(ready_queue, &stamp, 0);
            }
            xSemaphoreGive(mutex);
        }
    }
}
