#include <assert.h>
#include <stddef.h>
#include "calibration.h"

static void testGuidedCapture(void) {
    CalibrationCapture captures = {0};
    Calibration mapping;
    uint8_t axes[4] = {114, 140, 0, 255};
    uint8_t adjusted[4];
    uint64_t timestamp = 1000000;

    assert(!finishCapture(&captures, &mapping));
    startCapture(&captures, 0);
    assert(!captures.recording);
    for (unsigned batch = 0; batch < CAPTURE_COUNT; batch++) {
        startCapture(&captures, timestamp);
        assert(captures.recording);
        for (int i = 0; i < SAMPLES_PER_CAPTURE; i++) {
            captureSample(&captures, timestamp + CAPTURE_INTERVAL_US - 1, axes);
            assert(captures.count == batch * SAMPLES_PER_CAPTURE + i);
            timestamp += CAPTURE_INTERVAL_US;
            axes[0] = 112 + batch * 2;
            captureSample(&captures, timestamp, axes);
            captureSample(&captures, timestamp, axes);
        }
        assert(!captures.recording);
        assert(captures.count == (batch + 1) * SAMPLES_PER_CAPTURE);
        assert(finishCapture(&captures, &mapping) == (batch + 1 == CAPTURE_COUNT));
    }
    startCapture(&captures, timestamp);
    assert(!captures.recording);
    assert(validCalibration(&mapping));
    assert(mapping.centers[0] == 115 && mapping.radii[0] == 5);
    assert(mapping.centers[1] == 140 && mapping.radii[1] == 2);

    applyCalibration(adjusted, axes, NULL);
    assert(adjusted[0] == 118 && adjusted[1] == 140);
    applyCalibration(adjusted, axes, &mapping);
    assert(adjusted[0] == 127 && adjusted[1] == 127);
    assert(adjusted[2] == 0 && adjusted[3] == 255);
    applyCalibration(axes, axes, &mapping);
    assert(axes[0] == adjusted[0] && axes[1] == adjusted[1]);
    mapping.radii[0] = 0;
    assert(!validCalibration(&mapping));
    mapping.radii[0] = 17;
    assert(!validCalibration(&mapping));
}

int main(void) {
    testGuidedCapture();
    assert(adaptiveRadius(114, 112, 115) == 4);
    assert(adaptiveRadius(114, 112, 125) == 13);
    assert(adaptiveRadius(114, 0, 255) == 16);
    assert(recenterWithDeadZone(101, 114, 13) == 127);
    assert(recenterWithDeadZone(127, 114, 13) == 127);
    assert(recenterWithDeadZone(100, 114, 13) < 127);
    assert(recenterWithDeadZone(129, 114, 13) > 127);
    assert(recenterWithDeadZone(42, 0, 2) == 42);
    assert(recenterWithDeadZone(42, 255, 2) == 42);
    for (int center = 1; center < 255; center++) {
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
