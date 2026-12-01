#pragma once
#include <stdint.h>

// One action per continuous hold; unsigned subtraction tolerates millis wrap.
class TouchHold {
public:
    void begin(uint32_t now) { started = now; active = true; fired = false; }
    void reset() { active = false; fired = false; }
    bool trigger(uint32_t now) {
        if (!active || fired || uint32_t(now - started) < 5000) return false;
        fired = true;
        return true;
    }
    uint32_t remainingSeconds(uint32_t now) const {
        if (!active) return 5;
        const uint32_t elapsed = uint32_t(now - started);
        return elapsed >= 5000 ? 0 : (5000 - elapsed + 999) / 1000;
    }
    bool holding() const { return active; }
private:
    uint32_t started = 0;
    bool active = false, fired = false;
};
