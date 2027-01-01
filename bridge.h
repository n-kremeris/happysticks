#ifndef HAPPYSTICKS_BRIDGE_H
#define HAPPYSTICKS_BRIDGE_H

#include "calibration.h"

#define HAPPYSTICKS_TITLE_ID "HPSTK0001"
#define HAPPYSTICKS_BRIDGE_V1 0x48530101

enum { SAVE_IDLE, SAVE_PENDING, SAVE_DONE, SAVE_FAILED };

typedef struct {
    uint64_t timestamp;
    uint8_t raw[4];
    uint8_t adjusted[4];
    uint32_t calibrated;
    uint32_t saveStatus;
} StickSnapshot;

_Static_assert(sizeof(Calibration) == 8, "Unexpected calibration layout");
_Static_assert(sizeof(StickSnapshot) == 24, "Unexpected snapshot layout");

typedef struct {
    int (*getSnapshot)(StickSnapshot *snapshot);
    int (*saveMapping)(const Calibration *mapping);
} HappysticksConnection;

int happysticksGetSnapshot(StickSnapshot *snapshot);
int happysticksSaveMapping(const Calibration *mapping);

#endif
