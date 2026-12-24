#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

struct JSContext;
void k151_net_init(void);
void k151_net_install(void *context, struct JSContext *ctx);
void k151_net_dispatch(void *context);
// App-task only. The USB client never passes a passphrase through QuickJS.
esp_err_t k151_station_start(void);
int k151_station_state(void);
esp_err_t k151_station_join(const uint8_t *ssid, size_t ssid_len,
                            const uint8_t *key, size_t key_len);
// Optional loopback-only anchor. External TLS always requires SNTP and the IDF bundle.
esp_err_t k151_net_trust_der(const uint8_t *der, size_t length);
