#include "k151_net.h"
#include "transport.h"
#include "station.h"
#include "lwip/dns.h"
#include "lwip/tcpip.h"
#include "esp_crt_bundle.h"
#include <time.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "lwip/sockets.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#include "psa/crypto.h"

#if !LWIP_HAVE_LOOPIF || !defined(MBEDTLS_HAVE_TIME_DATE)
#error "Loopback and TLS certificate date checks are required"
#endif

typedef struct {
    uint32_t id;
    uint16_t port;
    unsigned timeout;
    char host[NAME_CAPACITY], address[NAME_CAPACITY];
} request;

// Only the owner task touches sockets and TLS. Under the lock we only copy
// bounded buffers and metadata, never allocate, run JS, or perform I/O.
static portMUX_TYPE lock = portMUX_INITIALIZER_UNLOCKED;
typedef struct {
    TaskHandle_t owner;
    char address[16];
    bool resolved;
    uint32_t ipv4;
    request req;
    net_state state;
    int error;
    uint8_t tx[CAPACITY], rx[CAPACITY];
    size_t queued, available;
} channel;
enum { CHANNELS = 2 };
static channel slots[CHANNELS];

static channel *lookup(uint32_t id) {
    return &slots[id % CHANNELS];
}
static uint32_t generation;
static mbedtls_x509_crt ca;
static bool trusted;

esp_err_t k151_net_trust_der(const uint8_t *der, size_t length) {
    if (!der || !length || length > 8192) return ESP_ERR_INVALID_ARG;
    if (generation || trusted || !slots[0].owner) return ESP_ERR_INVALID_STATE;
    if (mbedtls_x509_crt_parse_der(&ca,der,length)) return ESP_ERR_INVALID_ARG;
    trusted = true;
    return ESP_OK;
}

uint32_t net_open(uint16_t port, const char *name, unsigned timeout_ms, const char *address) {
    request req = {.port=port,.timeout=timeout_ms};
    strlcpy(req.address,address,sizeof req.address);
    if (name) strlcpy(req.host,name,sizeof req.host);
    portENTER_CRITICAL(&lock);
    for (int i = 0; i < CHANNELS; ++i) {
        if (!++generation) ++generation;
        channel *slot = lookup(generation);
        if (slot->req.id || !slot->owner) continue;
        req.id = generation;
        slot->req = req;
        slot->address[0] = 0;
        slot->resolved = false;
        slot->state = OPENING;
        slot->error = 0;
        slot->queued = slot->available = 0;
        break;
    }
    portEXIT_CRITICAL(&lock);
    if (req.id) xTaskNotifyGive(lookup(req.id)->owner);
    return req.id;
}

void net_cancel(uint32_t id) {
    channel *slot = lookup(id);
    portENTER_CRITICAL(&lock);
    if (slot->req.id == id) slot->req.id = 0;
    portEXIT_CRITICAL(&lock);
}

bool net_poll(uint32_t id, bool pull, snapshot *out) {
    channel *slot = lookup(id);
    portENTER_CRITICAL(&lock);
    bool current = slot->req.id == id;
    if (current) {
        out->size = pull ? slot->available : 0;
        if (out->size) {
            memcpy(out->data,slot->rx,out->size);
            slot->available = 0;
        }
        memcpy(out->address,slot->address,sizeof out->address);
        out->state = slot->state;
        out->credit = slot->state == CONNECTED ? CAPACITY-slot->queued : 0;
        out->error = slot->error;
    }
    portEXIT_CRITICAL(&lock);
    return current;
}

int net_write(uint32_t id, const uint8_t *data, size_t length) {
    channel *slot = lookup(id);
    int credit = -1;
    portENTER_CRITICAL(&lock);
    if (id == slot->req.id && slot->state == CONNECTED && length <= CAPACITY-slot->queued) {
        memcpy(slot->tx+slot->queued,data,length);
        slot->queued += length;
        credit = (int)(CAPACITY-slot->queued);
    }
    portEXIT_CRITICAL(&lock);
    return credit;
}

static int check(const request *r, int64_t deadline) {
    channel *slot = lookup(r->id);
    portENTER_CRITICAL(&lock);
    bool current = r->id == slot->req.id;
    portEXIT_CRITICAL(&lock);
    if (!current) return ECANCELED;
#ifdef K151_VOICE_HIL
    if (r->port == 443 && !strcmp(r->address,"example.com") &&
        !strcmp(r->host,"example.com") && k151_station_state() != 500) return ENETDOWN;
#endif
    return esp_timer_get_time() >= deadline ? ETIMEDOUT : 0;
}

static int64_t expiry(const request *r) {
    return esp_timer_get_time() + (int64_t)r->timeout * 1000;
}

static bool blocked(void) {
    return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR;
}

static int transmit(void *ctx, const unsigned char *bytes, size_t length) {
    int n = send(*(int *)ctx,bytes,length,0);
    return n < 0 && blocked() ? MBEDTLS_ERR_SSL_WANT_WRITE : n;
}

static int receive(void *ctx, unsigned char *bytes, size_t length) {
    int n = recv(*(int *)ctx,bytes,length,0);
    return n < 0 && blocked() ? MBEDTLS_ERR_SSL_WANT_READ : n;
}

static bool retry(int rc) {
    return rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE;
}

// lwIP copies the name and returns the generation, never a pointer into a
// worker stack. Cancellation can immediately release a slot during DNS.
static void resolved(const char *name, const ip_addr_t *ip, void *arg) {
    uint32_t id = (uint32_t)(uintptr_t)arg;
    channel *slot = lookup(id);
    portENTER_CRITICAL(&lock);
    if (slot->req.id == id) {
        slot->ipv4 = ip && IP_IS_V4(ip) ? ip4_addr_get_u32(ip_2_ip4(ip)) : 0;
        slot->resolved = true;
    }
    portEXIT_CRITICAL(&lock);
}

static void resolve_on_tcpip(void *arg) {
    uint32_t id = (uint32_t)(uintptr_t)arg;
    channel *slot = lookup(id);
    char name[NAME_CAPACITY];
    portENTER_CRITICAL(&lock);
    bool current = slot->req.id == id;
    if (current) memcpy(name,slot->req.address,sizeof name);
    portEXIT_CRITICAL(&lock);
    if (!current) return;
    ip_addr_t ip;
    err_t rc = dns_gethostbyname(name,&ip,resolved,arg);
    if (rc != ERR_INPROGRESS) resolved(name,rc == ERR_OK ? &ip : NULL,arg);
}

static int dial(const request *r, int fd, int64_t deadline) {
    channel *slot = lookup(r->id);
    struct sockaddr_in local = {
        .sin_family=AF_INET, .sin_port=htons(r->port),
        .sin_addr={.s_addr=htonl(INADDR_LOOPBACK)}
    };
    if (strcmp(r->address,"localhost") && inet_pton(AF_INET,r->address,&local.sin_addr) != 1) {
        if (tcpip_try_callback(resolve_on_tcpip,(void *)(uintptr_t)r->id) != ERR_OK) return EAGAIN;
        for (;;) {
            int rc = check(r,deadline);
            if (rc) return rc;
            portENTER_CRITICAL(&lock);
            bool done = slot->resolved;
            local.sin_addr.s_addr = slot->ipv4;
            portEXIT_CRITICAL(&lock);
            if (done) break;
            vTaskDelay(1);
        }
        if (!local.sin_addr.s_addr) return EHOSTUNREACH;
    }
    int error = check(r,deadline);
    if (error) return error;
    char address[16] = {0};
    if (!inet_ntop(AF_INET,&local.sin_addr,address,sizeof address)) return EINVAL;
    portENTER_CRITICAL(&lock);
    if (slot->req.id == r->id) memcpy(slot->address,address,sizeof address);
    portEXIT_CRITICAL(&lock);
    if (fcntl(fd,F_SETFL,O_NONBLOCK)) return errno;
    if (!connect(fd,(struct sockaddr *)&local,sizeof local)) return 0;
    if (errno != EINPROGRESS) return errno;
    for (;;) {
        int rc = check(r,deadline);
        if (rc) return rc;
        struct timeval wait = {.tv_usec=10000};
        fd_set writes, errors;
        FD_ZERO(&writes);
        FD_ZERO(&errors);
        FD_SET(fd,&writes);
        FD_SET(fd,&errors);
        rc = select(fd+1,NULL,&writes,&errors,&wait);
        if (rc < 0) return errno;
        if (rc) {
            int error = 0;
            socklen_t size = sizeof error;
            if (getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&size)) return errno;
            return error;
        }
    }
}

static bool local_trust(const request *r) {
    return trusted && (!strcmp(r->address,"localhost") || !strcmp(r->address,"127.0.0.1"));
}

static int secure(const request *r, int *fd, mbedtls_ssl_context *ssl,
                  mbedtls_ssl_config *conf, int64_t deadline) {
    int rc = mbedtls_ssl_config_defaults(conf,MBEDTLS_SSL_IS_CLIENT,
                                         MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc) return rc;
    mbedtls_ssl_conf_max_tls_version(conf,MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_authmode(conf,MBEDTLS_SSL_VERIFY_REQUIRED);
    if (local_trust(r)) {
        mbedtls_ssl_conf_ca_chain(conf,&ca,NULL);
    } else {
        if (!station_clock_ready() || time(NULL) < 1735689600) return EACCES;
        if (esp_crt_bundle_attach(conf) != ESP_OK) return EACCES;
    }
    if ((rc=mbedtls_ssl_setup(ssl,conf)) || (rc=mbedtls_ssl_set_hostname(ssl,r->host))) return rc;
    mbedtls_ssl_set_bio(ssl,fd,transmit,receive,NULL);
    for (;;) {
        if ((rc=check(r,deadline))) return rc;
        rc = mbedtls_ssl_handshake(ssl);
        if (!retry(rc)) return rc;
        vTaskDelay(1);
    }
}

static int exchange(const request *r, int fd, mbedtls_ssl_context *tls) {
    channel *slot = lookup(r->id);
    uint8_t tx[CAPACITY], rx[CAPACITY];
    size_t pending = 0;
    int64_t deadline = expiry(r);
    portENTER_CRITICAL(&lock);
    if (slot->req.id == r->id) slot->state = CONNECTED;
    portEXIT_CRITICAL(&lock);
    for (;;) {
        int rc = check(r,deadline);
        if (rc) return rc;
        portENTER_CRITICAL(&lock);
        bool current = slot->req.id == r->id;
        bool can_read = !slot->available;
        if (current && !pending && slot->queued) {
            pending = slot->queued;
            memcpy(tx,slot->tx,pending);
        }
        portEXIT_CRITICAL(&lock);
        if (!current) return ECANCELED;
        if (pending) {
            // A TLS WANT retry must see the exact same pointer and length.
            int n = tls ? mbedtls_ssl_write(tls,tx,pending) : transmit(&fd,tx,pending);
            if (n > 0) {
                portENTER_CRITICAL(&lock);
                if (slot->req.id == r->id) {
                    slot->queued -= (size_t)n;
                    memmove(slot->tx,slot->tx+n,slot->queued);
                }
                portEXIT_CRITICAL(&lock);
                pending = 0;
                deadline = expiry(r);
            } else if (!retry(n)) return n ? n : EPIPE;
        }
        if (can_read && !(tls && pending)) {
            int n = tls ? mbedtls_ssl_read(tls,rx,sizeof rx) : receive(&fd,rx,sizeof rx);
            if (n > 0) {
                portENTER_CRITICAL(&lock);
                if (slot->req.id == r->id) {
                    memcpy(slot->rx,rx,(size_t)n);
                    slot->available = (size_t)n;
                }
                portEXIT_CRITICAL(&lock);
                deadline = expiry(r);
            } else if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
            else if (!n) return tls ? ECONNRESET : 0;
            else if (!retry(n)) return n;
        }
        vTaskDelay(pdMS_TO_TICKS(2) + 1);
    }
}

static int session(const request *r) {
    bool encrypted = r->host[0] != 0;
    int64_t deadline = expiry(r);
    if (encrypted && !local_trust(r)) {
        while (!station_clock_ready()) {
            int rc = check(r,deadline);
            if (rc) return rc;
            vTaskDelay(1);
        }
    }
    int fd = socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if (fd < 0) return errno;
    int rc = dial(r,fd,deadline);
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_ssl_init(&ssl);
    mbedtls_ssl_config_init(&conf);
    if (!rc && encrypted) rc = secure(r,&fd,&ssl,&conf,deadline);
    if (!rc) {
        rc = exchange(r,fd,encrypted ? &ssl : NULL);
        if (encrypted && (rc == ECANCELED || rc == 0)) (void)mbedtls_ssl_close_notify(&ssl);
    }
    mbedtls_ssl_free(&ssl);
    mbedtls_ssl_config_free(&conf);
    close(fd);
    return rc;
}

static void run(void *arg) {
    channel *slot = arg;
    for (;;) {
        ulTaskNotifyTake(pdTRUE,portMAX_DELAY);
        portENTER_CRITICAL(&lock);
        request req = slot->req;
        bool start = req.id && slot->state == OPENING;
        portEXIT_CRITICAL(&lock);
        if (!start) continue;
        int result = session(&req);
        portENTER_CRITICAL(&lock);
        if (slot->req.id == req.id) {
            slot->state = result ? FAILED : ENDED;
            slot->error = result;
        }
        portEXIT_CRITICAL(&lock);
    }
}

void k151_net_init(void) {
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(psa_crypto_init() == PSA_SUCCESS ? ESP_OK : ESP_FAIL);
    mbedtls_x509_crt_init(&ca);
    for (int i=0; i<CHANNELS; i++) {
        unsigned caps = i == 0 ? MALLOC_CAP_INTERNAL : MALLOC_CAP_SPIRAM;
        if (xTaskCreatePinnedToCoreWithCaps(run, "k151_net", 20480, &slots[i], 2,
                                            &slots[i].owner, 0, caps | MALLOC_CAP_8BIT) != pdPASS)
            ESP_LOGE("k151_net","network task unavailable");
    }
}
