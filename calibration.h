#ifndef HAPPYSTICKS_CALIBRATION_H
#define HAPPYSTICKS_CALIBRATION_H

#include <stdint.h>

#define CAPTURE_COUNT 4
#define SAMPLES_PER_CAPTURE 5
#define CAPTURE_INTERVAL_US 50000

typedef struct {
    uint8_t centers[4];
    uint8_t radii[4];
} Calibration;

typedef struct {
    unsigned count;
    unsigned sums[4];
    uint8_t minimum[4];
    uint8_t maximum[4];
    uint64_t nextSample;
    int recording;
} CalibrationCapture;

static inline uint8_t adaptiveRadius(uint8_t center, uint8_t minimum, uint8_t maximum) {
    unsigned below = center - minimum;
    unsigned above = maximum - center;
    unsigned radius = (below > above ? below : above) + 2;
    return radius > 16 ? 16 : radius;
}

static inline uint8_t recenterWithDeadZone(uint8_t value, uint8_t center, uint8_t radius) {
    if (center == 0 || center == 255) return value;
    unsigned low = center > radius ? center - radius : 1;
    unsigned high = center + radius < 255 ? center + radius : 254;
    if (value < low) return value * 127u / low;
    if (value > high) return 127 + (value - high) * 128u / (255 - high);
    return 127;
}

static inline int validCalibration(const Calibration *mapping) {
    for (int axis = 0; axis < 4; axis++) {
        if (mapping->radii[axis] < 2 || mapping->radii[axis] > 16) return 0;
    }
    return 1;
}

static inline void applyCalibration(uint8_t output[4], const uint8_t input[4],
    const Calibration *mapping) {
    for (int axis = 0; axis < 4; axis++) {
        output[axis] = mapping ? recenterWithDeadZone(input[axis],
            mapping->centers[axis], mapping->radii[axis]) : input[axis];
    }
}

static inline void startCapture(CalibrationCapture *capture, uint64_t timestamp) {
    if (!timestamp || capture->recording || capture->count >= CAPTURE_COUNT * SAMPLES_PER_CAPTURE) return;
    capture->recording = 1;
    capture->nextSample = timestamp + CAPTURE_INTERVAL_US;
}

static inline void captureSample(CalibrationCapture *capture, uint64_t timestamp,
    const uint8_t axes[4]) {
    if (!capture->recording || timestamp < capture->nextSample) return;
    for (int axis = 0; axis < 4; axis++) {
        uint8_t value = axes[axis];
        capture->sums[axis] += value;
        if (!capture->count || value < capture->minimum[axis]) capture->minimum[axis] = value;
        if (!capture->count || value > capture->maximum[axis]) capture->maximum[axis] = value;
    }
    capture->count++;
    capture->recording = capture->count % SAMPLES_PER_CAPTURE != 0;
    capture->nextSample = timestamp + CAPTURE_INTERVAL_US;
}

static inline int finishCapture(const CalibrationCapture *capture, Calibration *mapping) {
    unsigned total = CAPTURE_COUNT * SAMPLES_PER_CAPTURE;
    if (capture->count != total) return 0;
    for (int axis = 0; axis < 4; axis++) {
        uint8_t center = (capture->sums[axis] + total / 2) / total;
        mapping->centers[axis] = center;
        mapping->radii[axis] = adaptiveRadius(center, capture->minimum[axis], capture->maximum[axis]);
    }
    return 1;
}

#endif
