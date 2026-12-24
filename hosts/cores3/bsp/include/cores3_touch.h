#pragma once
#include <stdbool.h>
#include <stdint.h>

// FT6336U TD_STATUS and P1_XH..P1_YL. The LCD's MADCTL 0x08 keeps
// the panel axes in native 320 x 240 landscape order.
static inline bool cores3_decode_touch(const uint8_t data[5], bool *pressed, int *x, int *y)
{
    const unsigned count = data[0] & 15;
    const unsigned event = data[1] >> 6;
    const int px = ((data[1] & 15) << 8) | data[2];
    const int py = ((data[3] & 15) << 8) | data[4];
    *pressed = false;
    *x = *y = 0;
    if (count == 0) return true;
    // Reject ambiguous contacts. The input queue cancels on error and
    // waits for a clean release before accepting another gesture.
    if (count != 1 || event == 3) return false;
    if (event == 1) return true;
    if (px >= 320 || py >= 240) return false;
    *pressed = true;
    *x = px;
    *y = py;
    return true;
}
