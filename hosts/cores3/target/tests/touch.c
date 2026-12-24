#define K151_TOUCH_TEST
#include "../main.c"
#include <assert.h>
#include <stdio.h>

int main(void) {
  touch_queue q = {0};
  for (int cycle = 0; cycle < 5; cycle++) {
    for (int i = 1; i <= 6; i++) {
      assert(touch_sample(&q, true, i, 20));
      assert(touch_sample(&q, true, i, 21));
      assert(touch_sample(&q, false, 0, 0));
    }
    for (int i = 1; i <= 6; i++) {
      touch_point p = touch_next(&q);
      assert(p.down && p.x == i && p.y == 20);
      p = touch_next(&q);
      assert(p.down && p.x == i && p.y == 21);
      p = touch_next(&q);
      assert(!p.down && p.x == i && p.y == 21);
    }
    assert(!touch_next(&q).down);
  }
  for (int overflow = 0; overflow <= 1; overflow++) {
    assert(touch_sample(&q, true, 42, 17));
    assert(touch_next(&q).down);
    if (overflow) {
      for (int i = 0; i < EDGE_CAPACITY; i++)
        assert(touch_sample(&q, i % 2 != 0, 99, 19));
      assert(!touch_sample(&q, false, 0, 0));
    } else {
      touch_cancel(&q);
    }
    assert(touch_sample(&q, true, 9, 9));
    assert(touch_sample(&q, false, 0, 0));
    assert(touch_sample(&q, true, 9, 9));
    touch_point p = touch_next(&q);
    assert(p.down && p.x == 0 && p.y == 0);
    p = touch_next(&q);
    assert(!p.down && p.x == 0 && p.y == 0);
    p = touch_next(&q);
    assert(p.down && p.x == 9 && p.y == 9);
    assert(touch_sample(&q, false, 0, 0));
    assert(!touch_next(&q).down);
  }
  puts("PASS: short taps, FIFO wrap, move, release, overflow, I/O error, rearm");
}
