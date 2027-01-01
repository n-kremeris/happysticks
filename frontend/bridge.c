#include <psp2/kernel/modulemgr.h>
#include "bridge.h"

int module_start(SceSize size, const void *args) {
    if (size != sizeof(HappysticksConnection *) || !args) return SCE_KERNEL_START_FAILED;
    HappysticksConnection *out = *(HappysticksConnection *const *)args;
    if (!out) return SCE_KERNEL_START_FAILED;
    out->getSnapshot = happysticksGetSnapshot;
    out->saveMapping = happysticksSaveMapping;
    return SCE_KERNEL_START_SUCCESS;
}
