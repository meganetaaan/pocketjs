#pragma once
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
enum { CAPACITY = 384, NAME_CAPACITY = 128 };
typedef enum { OPENING, CONNECTED, FAILED, ENDED } net_state;
typedef struct {
    net_state state;
    int error;
    char address[16];
    size_t size, credit;
    uint8_t data[CAPACITY];
} snapshot;

uint32_t net_open(uint16_t port, const char *name, unsigned timeout_ms, const char *address);
void net_cancel(uint32_t id);
bool net_poll(uint32_t id, bool pull, snapshot *out);
int net_write(uint32_t id, const uint8_t *data, size_t length);
