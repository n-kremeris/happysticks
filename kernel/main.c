#include <vitasdkkern.h>
#include <taihen.h>
#include <libk/string.h>
#include <libk/stdio.h>
#include <stddef.h>
#include "bridge.h"

#define HOOKS_NUM 2

static unsigned current_hook;
static SceUID hooks[HOOKS_NUM];
static tai_hook_ref_t refs[HOOKS_NUM];

typedef union {
    Calibration mapping;
    uint64_t bits;
} PackedMapping;

static uint64_t activeMapping;
static int serviceLock;
static int serviceReady;
static CalibrationCapture standaloneCapture;
static int chordHeld;
static PackedMapping pendingMapping;
static unsigned saveStatus;
static unsigned stopSaving;
static SceUID saveThread = -1;
static SceUID saveSema = -1;
static const char *calibrationPath = "ux0:Happysticks/Happysticks.cfg";
static const char *temporaryPath = "ux0:Happysticks/Happysticks.tmp";
static const char *backupPath = "ux0:Happysticks/Happysticks.bak";
static const char *bootLogPath = "ux0:Happysticks/boot.log";

static void logBoot(const char *message, int truncate) {
    SceUID fd = ksceIoOpen(bootLogPath,
        SCE_O_WRONLY | SCE_O_CREAT | (truncate ? SCE_O_TRUNC : SCE_O_APPEND), 0666);
    if (fd >= 0) {
        ksceIoWrite(fd, message, strlen(message));
        ksceIoClose(fd);
    }
}

static int loadCalibration(const char *path) {
    SceUID fd = ksceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0) return 0;
    char buffer[64];
    int bytes = ksceIoRead(fd, buffer, sizeof(buffer));
    ksceIoClose(fd);
    if (bytes <= 0 || bytes >= (int)sizeof(buffer) || memchr(buffer, 0, bytes)) return 0;
    buffer[bytes] = '\0';
    unsigned centers[4], radii[4];
    char extra;
    if (sscanf(buffer, "HSC1 %3u,%3u,%3u,%3u;%2u,%2u,%2u,%2u %c",
        &centers[0], &centers[1], &centers[2], &centers[3],
        &radii[0], &radii[1], &radii[2], &radii[3], &extra) != 8) return 0;

    PackedMapping active;
    for (int axis = 0; axis < 4; axis++) {
        if (centers[axis] > 255 || radii[axis] > 16) return 0;
        active.mapping.centers[axis] = centers[axis];
        active.mapping.radii[axis] = radii[axis];
    }
    if (!validCalibration(&active.mapping)) return 0;
    __atomic_store_n(&activeMapping, active.bits, __ATOMIC_RELAXED);
    return 1;
}

static int saveCalibration(const Calibration *mapping) {
    char buffer[64];
    const uint8_t *c = mapping->centers;
    const uint8_t *r = mapping->radii;
    int length = snprintf(buffer, sizeof(buffer), "HSC1 %u,%u,%u,%u;%u,%u,%u,%u\n",
        (unsigned)c[0], (unsigned)c[1], (unsigned)c[2], (unsigned)c[3],
        (unsigned)r[0], (unsigned)r[1], (unsigned)r[2], (unsigned)r[3]);
    if (length < 0 || length >= (int)sizeof(buffer)) return 0;

    SceUID fd = ksceIoOpen(temporaryPath, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0) return 0;
    int written = ksceIoWrite(fd, buffer, length);
    int closed = ksceIoClose(fd);
    if (written != length || closed < 0) goto failed;

    if (ksceIoRename(temporaryPath, calibrationPath) < 0) {
        // Some filesystems require the destination to be moved before a rename.
        SceIoStat stat;
        if (ksceIoGetstat(backupPath, &stat) >= 0 ||
            ksceIoRename(calibrationPath, backupPath) < 0) goto failed;
        if (ksceIoRename(temporaryPath, calibrationPath) < 0) {
            ksceIoRename(backupPath, calibrationPath);
            goto failed;
        }
    }
    ksceIoRemove(backupPath);
    return 1;

failed:
    ksceIoRemove(temporaryPath);
    return 0;
}

static int queueSave(PackedMapping next) {
    if (saveThread < 0 || __atomic_load_n(&saveStatus, __ATOMIC_ACQUIRE) == SAVE_PENDING) return 0;
    pendingMapping = next;
    __atomic_store_n(&saveStatus, SAVE_PENDING, __ATOMIC_RELEASE);
    if (ksceKernelSignalSema(saveSema, 1) >= 0) return 1;
    __atomic_store_n(&saveStatus, SAVE_FAILED, __ATOMIC_RELEASE);
    return 0;
}

static int saveWorker(SceSize argc, void *args) {
    (void)argc;
    (void)args;
    while (ksceKernelWaitSema(saveSema, 1, NULL) >= 0) {
        if (__atomic_load_n(&stopSaving, __ATOMIC_ACQUIRE)) break;
        if (__atomic_load_n(&saveStatus, __ATOMIC_ACQUIRE) != SAVE_PENDING) continue;
        PackedMapping next = pendingMapping;
        int saved = saveCalibration(&next.mapping);
        if (saved) __atomic_store_n(&activeMapping, next.bits, __ATOMIC_RELAXED);
        logBoot(saved ? "calibration saved\n" : "calibration save failed\n", 0);
        __atomic_store_n(&saveStatus, saved ? SAVE_DONE : SAVE_FAILED, __ATOMIC_RELEASE);
    }
    return 0;
}

static void processController(int port, SceCtrlData *ctrl, int count, int ret) {
    if (!ctrl || ret <= 0 || ret > count) return;
    PackedMapping active = { .bits = __atomic_load_n(&activeMapping, __ATOMIC_RELAXED) };
    const SceCtrlData *sample = &ctrl[ret - 1];
    if (!active.bits && port == 0 && sample->timeStamp > 0 && sample->timeStamp <= INT64_MAX &&
        !__sync_lock_test_and_set(&serviceLock, 1)) {
        if (serviceReady && __atomic_load_n(&saveStatus, __ATOMIC_ACQUIRE) != SAVE_PENDING &&
            !__atomic_load_n(&activeMapping, __ATOMIC_RELAXED)) {
            unsigned chord = SCE_CTRL_START | SCE_CTRL_SELECT;
            int held = (sample->buttons & chord) == chord;
            if (held && !chordHeld) startCapture(&standaloneCapture, sample->timeStamp);
            chordHeld = held;
            const uint8_t *axes = (const uint8_t *)sample + offsetof(SceCtrlData, lx);
            captureSample(&standaloneCapture, sample->timeStamp, axes);
            if (finishCapture(&standaloneCapture, &active.mapping)) {
                __atomic_store_n(&activeMapping, active.bits, __ATOMIC_RELAXED);
                if (!queueSave(active)) __atomic_store_n(&saveStatus, SAVE_FAILED, __ATOMIC_RELEASE);
            }
        }
        __sync_lock_release(&serviceLock);
    }
    if (!active.bits) return;
    for (int i = 0; i < ret; i++) {
        uint8_t *axes = (uint8_t *)&ctrl[i] + offsetof(SceCtrlData, lx);
        applyCalibration(axes, axes, &active.mapping);
    }
}

static int installHook(uint32_t nid, const void *func) {
    char message[64];
    SceUID hook = taiHookFunctionExportForKernel(KERNEL_PID,
        &refs[current_hook], "SceCtrl", TAI_ANY_LIBRARY, nid, func);
    snprintf(message, sizeof(message), "SceCtrl hook %08x returned %08x\n",
        (unsigned)nid, (unsigned)hook);
    logBoot(message, 0);
    if (hook < 0) return 0;
    hooks[current_hook++] = hook;
    return 1;
}

static int releaseHooks(void) {
    while (current_hook > 0) {
        unsigned index = current_hook - 1;
        if (taiHookReleaseForKernel(hooks[index], refs[index]) < 0) return 0;
        current_hook--;
    }
    return 1;
}

static int peekPatched(int port, SceCtrlData *ctrl, int count) {
    int ret = TAI_CONTINUE(int, refs[0], port, ctrl, count);
    processController(port, ctrl, count, ret);
    return ret;
}

static int readPatched(int port, SceCtrlData *ctrl, int count) {
    int ret = TAI_CONTINUE(int, refs[1], port, ctrl, count);
    processController(port, ctrl, count, ret);
    return ret;
}

static int calledByFrontend(void) {
    char title[16] = {0};
    return ksceKernelGetProcessTitleId(ksceKernelGetProcessId(), title, sizeof(title)) >= 0 &&
        memcmp(title, HAPPYSTICKS_TITLE_ID, sizeof(HAPPYSTICKS_TITLE_ID)) == 0;
}

int happysticksGetSnapshot(StickSnapshot *userSnapshot) {
    uint32_t state;
    ENTER_SYSCALL(state);
    int result = -1;
    if (!__sync_lock_test_and_set(&serviceLock, 1)) {
        if (serviceReady && calledByFrontend()) {
            unsigned status = __atomic_load_n(&saveStatus, __ATOMIC_ACQUIRE);
            PackedMapping active = { .bits = __atomic_load_n(&activeMapping, __ATOMIC_RELAXED) };
            StickSnapshot snapshot = { .calibrated = active.bits != 0, .saveStatus = status };
            SceCtrlData pad;

            // Continue at our peek hook so both plots use a single pre-remap sample.
            int previous = ksceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
            int count = previous < 0 ? 0 : TAI_CONTINUE(int, refs[0], 0, &pad, 1);
            if (previous >= 0 && previous != SCE_CTRL_MODE_ANALOG_WIDE)
                ksceCtrlSetSamplingMode(previous);
            if (count == 1 && pad.timeStamp > 0 && pad.timeStamp <= INT64_MAX) {
                snapshot.timestamp = pad.timeStamp;
                memcpy(snapshot.raw, &pad.lx, sizeof(snapshot.raw));
                applyCalibration(snapshot.adjusted, snapshot.raw, active.bits ? &active.mapping : NULL);
            }
            if (ksceKernelCopyToUser(userSnapshot, &snapshot, sizeof(snapshot)) >= 0)
                result = HAPPYSTICKS_BRIDGE_V1;
        }
        __sync_lock_release(&serviceLock);
    }
    EXIT_SYSCALL(state);
    return result;
}

int happysticksSaveMapping(const Calibration *userMapping) {
    uint32_t state;
    ENTER_SYSCALL(state);
    int result = -1;
    if (!__sync_lock_test_and_set(&serviceLock, 1)) {
        PackedMapping next;
        if (serviceReady && calledByFrontend() &&
            ksceKernelCopyFromUser(&next.mapping, userMapping, sizeof(next.mapping)) >= 0 &&
            validCalibration(&next.mapping) && queueSave(next)) result = HAPPYSTICKS_BRIDGE_V1;
        __sync_lock_release(&serviceLock);
    }
    EXIT_SYSCALL(state);
    return result;
}

int _start(SceSize argc, const void *args) __attribute__((weak, alias("module_start")));
int module_start(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    SceIoStat stat;
    if (ksceIoGetstat("ur0:tai/Happysticks/Happysticks.skprx", &stat) >= 0) {
        bootLogPath = "ur0:tai/Happysticks/boot.log";
        calibrationPath = "ur0:tai/Happysticks/Happysticks.cfg";
        temporaryPath = "ur0:tai/Happysticks/Happysticks.tmp";
        backupPath = "ur0:tai/Happysticks/Happysticks.bak";
    } else {
        ksceIoMkdir("ux0:Happysticks", 0777);
    }
    logBoot("module_start\n", 1);
    int loaded = loadCalibration(calibrationPath);
    if (!loaded && ksceIoGetstat(calibrationPath, &stat) < 0 && loadCalibration(backupPath)) {
        loaded = 1;
        ksceIoRename(backupPath, calibrationPath);
    }
    logBoot(loaded ? "using saved calibration\n" : "open Happysticks to calibrate\n", 0);

    if (!installHook(0xEA1D3A34, peekPatched) || !installHook(0x9B96A1AA, readPatched)) {
        if (releaseHooks()) {
            logBoot("hook setup failed, released installed hooks\n", 0);
            return SCE_KERNEL_START_FAILED;
        }
        logBoot("hook release failed, keeping module resident\n", 0);
        return SCE_KERNEL_START_SUCCESS;
    }
    saveSema = ksceKernelCreateSema("HappysticksSave", 0, 0, 1, NULL);
    if (saveSema >= 0) {
        saveThread = ksceKernelCreateThread("HappysticksSave", saveWorker,
            0x10000100, 0x4000, 0, 0, NULL);
        if (saveThread >= 0 && ksceKernelStartThread(saveThread, 0, NULL) < 0) {
            ksceKernelDeleteThread(saveThread);
            saveThread = -1;
        }
        if (saveThread < 0) {
            ksceKernelDeleteSema(saveSema);
            saveSema = -1;
        }
    }
    if (saveThread < 0) logBoot("could not start calibration save thread\n", 0);
    __sync_lock_test_and_set(&serviceLock, 1);
    serviceReady = 1;
    __sync_lock_release(&serviceLock);
    logBoot("startup complete\n", 0);
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    (void)argc;
    (void)args;
    if (__sync_lock_test_and_set(&serviceLock, 1)) return SCE_KERNEL_STOP_CANCEL;
    if (__atomic_load_n(&saveStatus, __ATOMIC_ACQUIRE) == SAVE_PENDING) {
        __sync_lock_release(&serviceLock);
        return SCE_KERNEL_STOP_CANCEL;
    }
    serviceReady = 0;
    if (!releaseHooks()) {
        __sync_lock_release(&serviceLock);
        return SCE_KERNEL_STOP_CANCEL;
    }
    if (saveThread >= 0) {
        __atomic_store_n(&stopSaving, 1, __ATOMIC_RELEASE);
        ksceKernelSignalSema(saveSema, 1);
        SceUInt timeout = 1000000;
        if (ksceKernelWaitThreadEnd(saveThread, NULL, &timeout) < 0 ||
            ksceKernelDeleteThread(saveThread) < 0) {
            __sync_lock_release(&serviceLock);
            return SCE_KERNEL_STOP_CANCEL;
        }
        saveThread = -1;
    }
    if (saveSema >= 0) {
        ksceKernelDeleteSema(saveSema);
        saveSema = -1;
    }
    __sync_lock_release(&serviceLock);
    return SCE_KERNEL_STOP_SUCCESS;
}
