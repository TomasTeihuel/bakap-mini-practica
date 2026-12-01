#include "touch_hold.h"
#include <assert.h>
#include <stdint.h>
int main() {
    TouchHold hold;
    assert(!hold.trigger(10000));
    hold.begin(100);
    assert(hold.remainingSeconds(100) == 5);
    assert(!hold.trigger(5099));
    hold.reset(); // Release before threshold must not cancel later.
    assert(!hold.trigger(6000));
    hold.begin(7000);
    assert(!hold.trigger(11999));
    assert(hold.trigger(12000));
    assert(!hold.trigger(12001));
    assert(!hold.trigger(20000)); // Holding longer never repeats cancellation.
    hold.reset();
    hold.begin(UINT32_MAX - 1000);
    assert(!hold.trigger(3998));
    assert(hold.trigger(3999)); // Exact five seconds across clock wrap.
    hold.reset();
    hold.begin(30000);
    assert(!hold.trigger(34000)); // Earlier holds must not accumulate.
}
