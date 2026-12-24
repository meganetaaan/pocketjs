#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

static inline bool cores3_readable(uint8_t address, unsigned start, unsigned count)
{
    unsigned end = start + count;
    if (start > 255 || count == 0 || count > 32) return false;
    if (address == 0x69)
        return (start == 0 && count == 1) || (start >= 0x0c && end <= 0x1b);
    return address == 0x68 && start >= 0x10 && end <= 0x13;
}

// Every byte must match the existing Si12T driver's setup or sensitivity
// settings. Never expose the PMIC, expander, display touch or IMU writes.
static inline bool cores3_writable(uint8_t address, const uint8_t *tx, size_t size)
{
    if (!size || size > 7) return false;
    if (size == 1) return cores3_readable(address, tx[0], 1);
    if (address != 0x68) return false;
    unsigned reg = tx[0];
    for (size_t i = 1; i < size; ++i, ++reg) {
        uint8_t v = tx[i];
        if (reg >= 2 && reg <= 6 && (v >> 4) == (v & 15)) continue;
        if (reg == 8 && v == 0x22) continue;
        if (reg == 9 && (v == 3 || v == 7 || v == 15)) continue;
        if (reg >= 10 && reg <= 15 && !v) continue;
        return false;
    }
    return true;
}
