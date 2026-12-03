#ifndef HAPPYSTICKS_CALIBRATION_H
#define HAPPYSTICKS_CALIBRATION_H

#include <stdint.h>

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

static inline uint8_t recenterAxis(uint8_t value, uint8_t center) {
    if (center == 0 || center == 255) return value;
    if (value <= center) return (uint8_t)((uint32_t)value * 127 / center);
    return (uint8_t)(127 + (uint32_t)(value - center) * 128 / (255 - center));
}

#endif
