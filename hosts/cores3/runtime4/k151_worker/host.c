#include "k151_worker.h"
#include "pocket/worker_runner.h"
#include "pocket/worker_ui.h"
#include "pocket_app/app.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <string.h>

void install_worker_bus(JSContext *ctx);
static TaskHandle_t owner;
static QueueHandle_t launches, started;
static SemaphoreHandle_t mutex, stopped;
static const char *source;
static size_t length;

// The app task alone touches these fields. The owner retains the core until
// the app has detached the channel bridge and explicitly stopped the runner.
static JSContext *ui;
static pocket_worker_runner *active;
static pocket_worker_ui *bridge;
static unsigned generation;
static bool starting;

static uint32_t word(const uint8_t *p) {
    uint32_t v;
    memcpy(&v,p,sizeof v);
    return v;
}

// PKBD v1, source section 8. This target keeps source for the worker;
// QuickJS bytecode for the UI is still selected by pocket_app.
static bool worker_source(const pocket_app_image *image) {
    if (!image || !image->bundle || image->bundle_size < 72) return false;
    const uint8_t *p = image->bundle;
    size_t end = image->bundle_size - 8;
    if (memcmp(p,"PKBD",4) || word(p+4)!=1) return false;
    uint32_t count = word(p+12);
    if (count > (end-64)/16) return false;
    size_t floor = 64+count*16;
    unsigned last = 0;
    for (unsigned i=0;i<count;++i) {
        const uint8_t *row = p+64+i*16;
        uint32_t kind = word(row), off = word(row+8), size = word(row+12);
        if (kind<=last || word(row+4) || off%16 || off<floor || off>end || size>end-off)
            return false;
        last = kind;
        floor = off+size;
        if (kind==8) {
            if (size<2 || p[floor-1] || memchr(p+off,0,size-1)) return false;
            source = (const char *)(p+off);
            length = size-1;
        }
    }
    return source != NULL;
}

static void lock_core(void *ctx) { xSemaphoreTake(mutex,portMAX_DELAY); }
static void unlock_core(void *ctx) { xSemaphoreGive(mutex); }
static void wake(void *ctx) { xTaskNotifyGive(owner); }
static uint64_t now(void *ctx) { return esp_timer_get_time(); }
static void wait_until(void *ctx, uint64_t deadline) {
    uint64_t t = now(NULL);
    if (deadline<=t) return;
    TickType_t ticks = portMAX_DELAY;
    if (deadline!=UINT64_MAX) {
        uint64_t ms = (deadline-t-1)/1000+1;
        ticks = pdMS_TO_TICKS(ms>60000 ? 60000 : ms);
        if (!ticks) ticks=1;
    }
    ulTaskNotifyTake(pdTRUE,ticks);
}
static int32_t mount_bus(void *ctx, JSContext *js) {
    install_worker_bus(js);
    return JS_HasException(js) ? -1 : 0;
}
static void *allocate(void *opaque, size_t n) {
    return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void *zero(void *opaque, size_t n, size_t size) {
    return heap_caps_calloc(n, size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static void release(void *opaque, void *p) { heap_caps_free(p); }
static void *resize(void *opaque, void *p, size_t n) {
    return heap_caps_realloc(p,n,MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
}
static size_t usable(const void *p) {
    return p ? heap_caps_get_allocated_size((void *)p) : 0;
}
static const JSMallocFunctions allocator = {
    .js_malloc=allocate, .js_calloc=zero, .js_free=release,
    .js_realloc=resize, .js_malloc_usable_size=usable
};

static void run_worker(void *arg) {
    unsigned id;
    for (;;) {
        xQueueReceive(launches,&id,portMAX_DELAY);
        pocket_worker_runner_config config = {
            .struct_size=sizeof config,
            .core={.generation=id, .lock=lock_core, .unlock=unlock_core,
                   .wake=wake, .now_micros=now},
            .realm={.allocator=&allocator, .mount=mount_bus,
                    .heap_limit=1024*1024, .stack_limit=96*1024,
                    .max_bytes=2048, .max_facts=8, .max_jobs=16},
            .source=source, .source_size=length, .wait=wait_until, .start_paused=1,
        };
        pocket_worker_runner *runner = pocket_worker_runner_create(&config);
        if (pocket_worker_runner_failed(runner)) {
            ESP_LOGE("k151","worker bootstrap failed: %.120s",pocket_worker_runner_error(runner));
            pocket_worker_runner_destroy(runner);
            runner=NULL;
        }
        xQueueSend(started,&runner,portMAX_DELAY);
        if (!runner) continue;
        pocket_worker_runner_run(runner);
        // stop sets its flag before it finishes interrupting the realm.
        // Do not destroy the runner until the final caller is off its stack.
        xSemaphoreTake(stopped,portMAX_DELAY);
        pocket_worker_runner_destroy(runner);
        ESP_LOGI("k151","worker closed generation=%u",id);
    }
}

static void close_worker(void) {
    if (bridge) pocket_worker_ui_detach(bridge);
    bridge=NULL;
    pocket_worker_runner *runner = active;
    active=NULL;
    if (runner) {
        pocket_worker_runner_stop(runner);
        xSemaphoreGive(stopped);
    }
}
static bool launch(void) {
    if (active || starting || !owner) return false;
    unsigned id=generation+1;
    if (!id || !xQueueSend(launches,&id,0)) return false;
    generation=id;
    starting=true;
    return true;
}
static JSValue control(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    double op;
    if (argc!=1 || !JS_IsNumber(argv[0]) || JS_ToFloat64(ctx,&op,argv[0]) ||
        (op!=0 && op!=1)) return JS_ThrowTypeError(ctx,"expected close or launch");
    if (op==1) return JS_NewBool(ctx,launch());
    if (!active) return JS_FALSE;
    close_worker();
    return JS_TRUE;
}
static JSValue ready(JSContext *ctx, JSValueConst self, int argc, JSValueConst *argv) {
    return JS_NewBool(ctx,bridge!=NULL);
}

void worker_install(void *context, JSContext *ctx) {
    ui=ctx;
    if (!worker_source(pocket_app_embedded())) {
        ESP_LOGE("k151","missing or invalid worker source");
        return;
    }
    mutex=xSemaphoreCreateMutex();
    stopped=xSemaphoreCreateBinary();
    launches=xQueueCreate(1,sizeof(unsigned));
    started=xQueueCreate(1,sizeof(active));
    if (!stopped || !mutex || !launches || !started ||
        xTaskCreatePinnedToCoreWithCaps(run_worker,"worker",128*1024,NULL,3,
            &owner,0,MALLOC_CAP_SPIRAM|MALLOC_CAP_8BIT)!=pdPASS) {
        ESP_LOGE("k151","worker allocation failed");
        return;
    }
    JSValue global=JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx,global,"workerReady",JS_NewCFunction(ctx,ready,"workerReady",0));
    JS_SetPropertyStr(ctx,global,"workerControl",JS_NewCFunction(ctx,control,"workerControl",1));
    JS_FreeValue(ctx,global);
    launch();
}

void worker_frame(void *context) {
    if (starting && xQueueReceive(started,&active,0)) {
        starting=false;
        if (!active) return;
        bridge=pocket_worker_ui_attach(ui,pocket_worker_runner_core(active));
        if (!bridge) {
            JS_FreeValue(ui,JS_GetException(ui));
            ESP_LOGE("k151","worker attach failed");
            close_worker();
            return;
        }
        ESP_LOGI("k151","worker ready generation=%u source=%u",generation,(unsigned)length);
        pocket_worker_runner_resume(active);
    }
    if (!bridge) return;
    if (pocket_worker_runner_failed(active)) {
        ESP_LOGE("k151","worker fault %.120s",pocket_worker_runner_error(active));
        close_worker();
    } else if (pocket_worker_ui_latch(bridge)<0) {
        JS_FreeValue(ui,JS_GetException(ui));
        ESP_LOGE("k151","worker latch failed");
        close_worker();
    }
}
