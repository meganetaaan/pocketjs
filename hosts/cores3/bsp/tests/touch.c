#include "../include/cores3_touch.h"
#include <assert.h>
#include <stdio.h>

int main(void)
{
    bool down;
    int x, y;
    uint8_t report[5] = {1, 0, 0, 0, 0};
    assert(cores3_decode_touch(report, &down, &x, &y) && down && !x && !y);
    report[1] = 0x81;
    report[2] = 63;
    report[3] = 0x10;
    report[4] = 239;
    assert(cores3_decode_touch(report, &down, &x, &y) && down && x == 319 && y == 239);
    report[2] = 64;
    assert(!cores3_decode_touch(report, &down, &x, &y) && !down);
    report[2] = 63;
    report[4] = 240;
    assert(!cores3_decode_touch(report, &down, &x, &y) && !down);
    report[1] = 0x40;
    assert(cores3_decode_touch(report, &down, &x, &y) && !down);
    report[1] = 0xc0;
    assert(!cores3_decode_touch(report, &down, &x, &y) && !down);
    report[1] = report[4] = 0;
    report[0] = 2;
    assert(!cores3_decode_touch(report, &down, &x, &y) && !down);
    report[0] = 0;
    assert(cores3_decode_touch(report, &down, &x, &y) && !down);
    puts("PASS FT6336U synthetic reports");
}
