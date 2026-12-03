#include <assert.h>
#include "calibration.h"

int main(void) {
    assert(adaptiveRadius(114, 112, 115) == 4);
    assert(adaptiveRadius(114, 112, 125) == 13);
    assert(adaptiveRadius(114, 0, 255) == 16);
    assert(recenterWithDeadZone(101, 114, 13) == 127);
    assert(recenterWithDeadZone(127, 114, 13) == 127);
    assert(recenterWithDeadZone(100, 114, 13) < 127);
    assert(recenterWithDeadZone(129, 114, 13) > 127);
    assert(recenterAxis(0, 100) == 0);
    assert(recenterAxis(100, 100) == 127);
    assert(recenterAxis(255, 100) == 255);
    assert(recenterAxis(130, 130) == 127);
    assert(recenterAxis(0, 130) == 0);
    assert(recenterAxis(255, 130) == 255);
    assert(recenterAxis(64, 100) < 127);
    assert(recenterAxis(180, 100) > 127);
    assert(recenterAxis(0, 0) == 0);
    assert(recenterAxis(255, 255) == 255);
    for (int center = 1; center < 255; center++) {
        assert(recenterAxis(0, center) == 0);
        assert(recenterAxis(center, center) == 127);
        assert(recenterAxis(255, center) == 255);
        for (int value = 1; value < 256; value++)
            assert(recenterAxis(value, center) >= recenterAxis(value - 1, center));
        for (int radius = 2; radius <= 16; radius++) {
            assert(recenterWithDeadZone(0, center, radius) == 0);
            assert(recenterWithDeadZone(center, center, radius) == 127);
            assert(recenterWithDeadZone(255, center, radius) == 255);
            for (int value = 1; value < 256; value++) {
                assert(recenterWithDeadZone(value, center, radius) >=
                    recenterWithDeadZone(value - 1, center, radius));
            }
        }
    }
}
