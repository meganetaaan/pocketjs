#include "../include/cores3_sensor.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    uint8_t data[7] = {0};
    for (unsigned address = 0; address < 128; ++address) {
        for (unsigned reg = 0; reg <= 255; ++reg) {
            data[0] = reg;
            if (address != 0x68 && address != 0x69) {
                assert(!cores3_readable(address, reg, 1));
                assert(!cores3_writable(address, data, 1));
            }
            for (unsigned value = 0; value <= 255; ++value) {
                data[1] = value;
                bool sensitivity = reg >= 2 && reg <= 6 && !(value % 17);
                bool mode = (reg == 8 && value == 34) ||
                            (reg == 9 && (value == 3 || value == 7 || value == 15));
                bool clear = reg >= 10 && reg <= 15 && !value;
                bool expected = address == 0x68 && (sensitivity || mode || clear);
                assert(cores3_writable(address, data, 2) == expected);
            }
        }
    }
    assert(cores3_readable(0x69, 0x0c, 12));
    assert(!cores3_readable(0x69, 0x0c, 16));
    assert(cores3_readable(0x68, 0x10, 3));
    assert(!cores3_readable(0x68, 0x10, 4));
    data[0] = 10;
    data[1] = 0;
    assert(cores3_writable(0x68, data, 7));
    data[0] = 11;
    assert(!cores3_writable(0x68, data, 7));
    data[0] = 2;
    assert(cores3_writable(0x68, data, 6));
    assert(!cores3_writable(0x68, data, 7));
    puts("PASS sensor policy, all 7-bit addresses, selectors, single-byte values");
}
