#include <vitasdkkern.h>
#include <taihen.h>
#include <libk/string.h>
#include <libk/stdio.h>
#include <libk/stdlib.h>
#include <math.h>
#include "calibration.h"

#define HOOKS_NUM   3  // Hooked functions num
#define STARTUP_SAMPLES 10
#define GUIDED_BATCH 5
#define GUIDED_SAMPLES (4 * GUIDED_BATCH)

static uint8_t current_hook = 0;
static SceUID hooks[HOOKS_NUM];
static tai_hook_ref_t refs[HOOKS_NUM];

typedef struct {
    unsigned leftInner, leftOuter, leftSlowRange, leftSlowMax;
    unsigned rightInner, rightOuter, rightSlowRange, rightSlowMax;
    unsigned diagonal;
    char leftRescale, rightRescale, wide;
} Config;

static const Config defaultConfig = {
    .leftInner = 5, .rightInner = 5, .leftOuter = 127, .rightOuter = 127,
    .leftRescale = 'n', .rightRescale = 'n', .wide = 'n'
};
static Config config;
static int adaptiveCalibration;
static int guidedCalibration;
static unsigned requiredSamples = STARTUP_SAMPLES;

static uint32_t centerSums[4];
static uint8_t centers[4] = {127, 127, 127, 127};
static uint8_t axisDeadZones[4];
static uint32_t activeMapping[2];
static unsigned calibrationRound;
static uint8_t centerSamples = 0;
static uint64_t nextCenterSample = 0;
static volatile int centerSamplingLock = 0;
static int guideChordHeld;
static int guideCapturing;
static SceUID diagnosticThread = -1;
static unsigned diagnosticsActive;
static unsigned diagnosticsStop;

typedef struct {
    uint64_t timestamp;
    uint8_t axes[4];
} CalibrationSample;

typedef struct {
    unsigned calls;
    unsigned valid;
    int port, result, count;
    uint64_t timestamp;
    uint8_t raw[4], output[4];
} HookSnapshot;

static CalibrationSample calibrationTrace[GUIDED_SAMPLES];
static HookSnapshot hookTrace[2];
static int hookTraceLock;

static const char *const configPaths[] = {
    "ur0:tai/Happysticks/Happysticks.cfg",
    "ux0:Happysticks/Happysticks.cfg",
    "ux0:data/Happysticks/config.txt"
};
static const char *bootLogPath = "ux0:Happysticks/boot.log";

static void logBoot(const char *message, int truncate) {
    SceUID fd = ksceIoOpen(bootLogPath,
        SCE_O_WRONLY | SCE_O_CREAT | (truncate ? SCE_O_TRUNC : SCE_O_APPEND), 0666);
    if (fd >= 0) {
        ksceIoWrite(fd, message, strlen(message));
        ksceIoClose(fd);
    }
}

static void (*patchFuncLeft)(uint8_t *x, uint8_t *y, int dead, int deadOuter, int slowTrv, int slowMax, int diagScale);
static void (*patchFuncRight)(uint8_t *x, uint8_t *y, int dead, int deadOuter, int slowTrv, int slowMax, int diagScale);

// Courtesy of rsn8887
// Thanks u/lizin5ths for outer deadzone idea
void rescaleAnalogs(uint8_t *x, uint8_t *y, int dead, int deadOuter, int slowTrv, int slowMax, int diagScale) {
    //radial and scaled deadzone
    //http://www.third-helix.com/2013/04/12/doing-thumbstick-dead-zones-right.html
    //input and output values go from 0...255;

    // [step 1] deadzone covers the entire range, always centre

    if (dead > 126) {
        *x = 127;
        *y = 127;
        return;
    }

    // [step 2] check if both deadzones off

    // outer deadzone on/off check
    if (dead < 0) dead = 0;
    if (deadOuter <= 0 || deadOuter > 127) deadOuter = 127;
    // if both deadzones are off, return
    if (dead == 0 && deadOuter == 127) return;

    // [step 3] check if stick within inner deadzone range

    float analogX = (float) *x - 127.0f;
    float analogY = (float) *y - 127.0f;
    float magnitude = sqrt(analogX * analogX + analogY * analogY);
    float deadZone = (float) dead;
    // for rescaleAnalogs(), use "<=" instead of "<", since "deadOuter >= dead + 1"
    if (magnitude <= deadZone){
        *x = 127;
        *y = 127;
        return;
    }

    // [step 4] check if stick within slow mode range

    // ensure inner deadzone and outer deadzone not overlapping
    // "deadOuter = dead + 1" to avoid "deadOuter == dead" which would cause "/0" (divide by 0) error later in [step 5]
    if (deadOuter <= dead) deadOuter = dead + 1;

    // check if slow mode config is legit
    // doesn't meet minimum requirement (non-dz range < 10), mode unavailable, force slow mode = off
    if ((deadOuter - dead) < 10) slowTrv = 0;
    // slow mode = on, but lower than min range (5), auto correct to min
    else if (slowTrv != 0 && slowTrv < 5) slowTrv = 5;
    // slow mode = on, but higher than max range (50% of non-dz range), auto correct to max
    else if (slowTrv > (deadOuter - dead) / 2) slowTrv = (deadOuter - dead) / 2;

    float slowZoneEnd = (float) (dead + slowTrv);
    float slowMaximum = 0.0f;

    float absAnalogX = fabs(analogX);
    float absAnalogY = fabs(analogY);

    // slow mode for rescaleAnalogs(), rescale output using slow mode config
    if (slowTrv != 0){
        // check if slow mode max output setting is legit (5 ~ slowTrv), auto correct to min or max
        if (slowMax < 5) slowMax = 5;
        else if (slowMax > slowTrv) slowMax = slowTrv;
        float slowTravel = (float) slowTrv;
        slowMaximum = (float) slowMax;

        // calculate slow mode output
        if (magnitude <= slowZoneEnd){
            // find scaled axis values with magnitudes between zero and slowMaximum
            float scalingFactor = (slowZoneEnd / magnitude) * ((magnitude - deadZone) / slowTravel) * (slowMaximum / slowZoneEnd);
            analogX = (analogX * scalingFactor);
            analogY = (analogY * scalingFactor);

            // clamp to ensure results will always lie between 0 and slowMaximum
            float clampingFactor = 1.0f;
            absAnalogX = fabs(analogX);
            absAnalogY = fabs(analogY);
            if (absAnalogX > slowMaximum || absAnalogY > slowMaximum){
                if (absAnalogX > absAnalogY)
                    clampingFactor = slowMaximum / absAnalogX;
                else
                    clampingFactor = slowMaximum / absAnalogY;
            }
            *x = (uint8_t) ((clampingFactor * analogX) + 127.0f);
            *y = (uint8_t) ((clampingFactor * analogY) + 127.0f);
            return;
        }
    }

    // [step 5] rescaling, outer deadzone

    float deadZoneOuter = (float) deadOuter;

    // if slow mode = on, set "imaginary" inner deadzone value for scaling factor calculation
    if (slowTrv != 0){
        deadZone = deadZoneOuter - 127.0f * (deadZoneOuter - slowZoneEnd) / (127.0f - slowMaximum);
    }
    if (magnitude > slowZoneEnd){
        //adjust maximum magnitude
        float maximum;
        if (absAnalogX > absAnalogY)
            maximum = sqrt(127.0f * 127.0f + ((127.0f * analogY) / absAnalogX) * ((127.0f * analogY) / absAnalogX));
        else
            maximum = sqrt(127.0f * 127.0f + ((127.0f * analogX) / absAnalogY) * ((127.0f * analogX) / absAnalogY));

        // diagonal scaling
        float diagScaleFactor = 1.0f;
        if (diagScale > 0){
            if (diagScale > 42) diagScale = 42;
            // convert user friendly config (1 ~ 42) to (141 ~ 100) for calculation 
            diagScale = (-1) * (diagScale - 142);
            // (float) diagScale * 1.27f range = (179.07f ~ 127.00f)
            if (((float) diagScale * 1.27f) < maximum) diagScaleFactor = maximum / ((float) diagScale * 1.27f);
        }

        if (maximum > 1.25f * 127.0f) maximum = 1.25f * 127.0f;
        if (maximum < magnitude) maximum = magnitude;

        // find scaled axis values with magnitudes between slow mode boundary and max output
        float scalingFactor = maximum / magnitude * (magnitude - deadZone) / ((maximum - (127.0f - deadZoneOuter)) - deadZone);
        analogX = (analogX * scalingFactor * diagScaleFactor);
        analogY = (analogY * scalingFactor * diagScaleFactor);

        // clamp to ensure results will always lie between 0 and 255
        absAnalogX = fabs(analogX);
        absAnalogY = fabs(analogY);
        // check if result within range "-128 ~ 128" (-1 ~ 255)
        if (absAnalogX > 128.0f || absAnalogY > 128.0f){
            float clampingFactor = 1.0f;
            if (absAnalogX > absAnalogY) clampingFactor = 128.0f / absAnalogX;
            else clampingFactor = 128.0f / absAnalogY;

            analogX = (clampingFactor * analogX);
            analogY = (clampingFactor * analogY);

            // when "result < -127", use 0.992188f (= 127.0f / 128.0f) to bring it back to -127 (0)
            if (analogX < -127.0f || analogY < -127.0f){
                analogX = 0.992188f * analogX;
                analogY = 0.992188f * analogY;
            }
        }

        // convert results back to 0 ~ 255 from -127 ~ 128
        *x = (uint8_t) (analogX + 127.0f);
        *y = (uint8_t) (analogY + 127.0f);
        return;
    }
    // (debug) something is wrong if code execution ended up here
    // return;
}

void deadzoneAnalogs(uint8_t *x, uint8_t *y, int dead, int deadOuter, int slowTrv, int slowMax, int diagScale) {
    // diagScale unused in deadzoneAnalogs()

    // [step 1] deadzone covers the entire range, always centre

    if (dead > 126) {
        *x = 127;
        *y = 127;
        return;
    }

    // [step 2] check if both deadzones off

    // outer deadzone on/off check
    if (dead < 0) dead = 0;
    if (deadOuter <= 0 || deadOuter > 127) deadOuter = 127;
    // if both deadzones are off, return
    if (dead == 0 && deadOuter == 127) return;

    int deltaX = (int)*x - 127;
    int deltaY = (int)*y - 127;
    int distanceSquared = deltaX * deltaX + deltaY * deltaY;
    int innerSquared = dead * dead;
    int outer = deadOuter < dead ? dead : deadOuter;
    if (distanceSquared < innerSquared ||
        (distanceSquared == innerSquared && outer != dead)) {
        *x = 127;
        *y = 127;
        return;
    }

    if (deadOuter == 127 && slowTrv == 0) return;
    float magnitude = sqrt(distanceSquared);

    // [step 4] check if stick within slow mode range

    // ensure inner deadzone and outer deadzone not overlapping
    if (deadOuter < dead) deadOuter = dead;

    // check if slow mode config is legit
    // doesn't meet minimum requirement (non-dz range < 10), mode unavailable, force slow mode = off
    if ((deadOuter - dead) < 10) slowTrv = 0;
    // slow mode = on, but lower than min range (5), auto correct to min
    else if (slowTrv != 0 && slowTrv < 5) slowTrv = 5;
    // slow mode = on, but higher than max range (50% of non-dz range), auto correct to max
    else if (slowTrv > (deadOuter - dead) / 2) slowTrv = (deadOuter - dead) / 2;

    // slow mode for deadzoneAnalogs(), always output magnitude slow mode max
    if (slowTrv != 0){
        // check if slow mode max output setting is legit (5 ~ slowTrv), auto correct to min or max
        if (slowMax < 5) slowMax = 5;
        else if (slowMax > slowTrv) slowMax = slowTrv;
        float slowZoneEnd = (float) (dead + slowTrv);
        float slowMaximum = (float) slowMax;

        // calculate slow mode output
        // check magnitude > 0.0f to prevent division-by-zero edge-case bug
        if (magnitude > 0.0f && magnitude <= slowZoneEnd) {
            float scalingFactor = slowMaximum / magnitude;
            *x = (uint8_t) ((scalingFactor * deltaX) + 127.0f);
            *y = (uint8_t) ((scalingFactor * deltaY) + 127.0f);
            return;
        }
    }
    
    if (deadOuter != 127 && distanceSquared >= deadOuter * deadOuter) {
        int absX = deltaX < 0 ? -deltaX : deltaX;
        int absY = deltaY < 0 ? -deltaY : deltaY;
        // The boundary between cardinal and diagonal directions is tan(22.5 degrees).
        *x = absX * 10000 >= absY * 4142 ? (deltaX < 0 ? 0 : 255) : 127;
        *y = absY * 10000 >= absX * 4142 ? (deltaY < 0 ? 0 : 255) : 127;
    }
}

void patchData(uint8_t *data) {
    if (adaptiveCalibration) {
        uint32_t left = __atomic_load_n(&activeMapping[0], __ATOMIC_ACQUIRE);
        if (left) {
            uint32_t right = __atomic_load_n(&activeMapping[1], __ATOMIC_RELAXED);
            data[12] = recenterWithDeadZone(data[12], left, left >> 16);
            data[13] = recenterWithDeadZone(data[13], left >> 8, left >> 24);
            data[14] = recenterWithDeadZone(data[14], right, right >> 16);
            data[15] = recenterWithDeadZone(data[15], right >> 8, right >> 24);
            return;
        }
    } else if (__atomic_load_n(&centerSamples, __ATOMIC_ACQUIRE) == requiredSamples) {
        for (int axis = 0; axis < 4; axis++) data[12 + axis] = recenterAxis(data[12 + axis], centers[axis]);
    }
    patchFuncLeft(&data[12], &data[13], config.leftInner, config.leftOuter, config.leftSlowRange, config.leftSlowMax, config.diagonal);
    patchFuncRight(&data[14], &data[15], config.rightInner, config.rightOuter, config.rightSlowRange, config.rightSlowMax, config.diagonal);
}

void sampleCenter(const SceCtrlData *ctrl) {
    // Early digital reads can return a negative timestamp and placeholder axes.
    if (ctrl->timeStamp == 0 || ctrl->timeStamp > INT64_MAX) return;
    if ((!guidedCalibration &&
         __atomic_load_n(&centerSamples, __ATOMIC_ACQUIRE) == requiredSamples) ||
        __sync_lock_test_and_set(&centerSamplingLock, 1)) return;
    unsigned samples = __atomic_load_n(&centerSamples, __ATOMIC_RELAXED);
    if (guidedCalibration) {
        unsigned chord = SCE_CTRL_START | SCE_CTRL_SELECT;
        int held = (ctrl->buttons & chord) == chord;
        if (held && !guideChordHeld && !guideCapturing) {
            if (samples == requiredSamples) {
                memset(centerSums, 0, sizeof(centerSums));
                samples = 0;
                calibrationRound++;
                __atomic_store_n(&centerSamples, 0, __ATOMIC_RELAXED);
            }
            guideCapturing = 1;
            nextCenterSample = ctrl->timeStamp + 50000;
        }
        guideChordHeld = held;
        if (!guideCapturing) goto unlock;
    }
    if (samples == requiredSamples) goto unlock;
    if (nextCenterSample == 0) nextCenterSample = ctrl->timeStamp + 50000;
    if (ctrl->timeStamp >= nextCenterSample) {
        const uint8_t *data = (const uint8_t *)ctrl;
        for (int axis = 0; axis < 4; axis++) centerSums[axis] += data[12 + axis];
        calibrationTrace[samples].timestamp = ctrl->timeStamp;
        memcpy(calibrationTrace[samples].axes, data + 12, 4);
        nextCenterSample = ctrl->timeStamp + 50000;
        samples++;
        if (guidedCalibration && samples % GUIDED_BATCH == 0) guideCapturing = 0;
        if (samples == requiredSamples) {
            for (int axis = 0; axis < 4; axis++) {
                unsigned rounding = adaptiveCalibration ? samples / 2 : 0;
                centers[axis] = (centerSums[axis] + rounding) / samples;
                if (!adaptiveCalibration) continue;
                uint8_t minimum = centers[axis], maximum = centers[axis];
                for (unsigned i = 0; i < samples; i++) {
                    uint8_t value = calibrationTrace[i].axes[axis];
                    if (value < minimum) minimum = value;
                    if (value > maximum) maximum = value;
                }
                axisDeadZones[axis] = adaptiveRadius(centers[axis], minimum, maximum);
            }
            if (adaptiveCalibration) {
                // Publish both axes of each stick together.
                for (int stick = 1; stick >= 0; stick--) {
                    int axis = 2 * stick;
                    uint32_t mapping = centers[axis] | ((uint32_t)centers[axis + 1] << 8) |
                        ((uint32_t)axisDeadZones[axis] << 16) | ((uint32_t)axisDeadZones[axis + 1] << 24);
                    __atomic_store_n(&activeMapping[stick], mapping, __ATOMIC_RELEASE);
                }
            }
        }
        __atomic_store_n(&centerSamples, samples, __ATOMIC_RELEASE);
    }
unlock:
    __sync_lock_release(&centerSamplingLock);
}

static void processController(int hook, int port, SceCtrlData *ctrl, int count, int ret) {
    int valid = ctrl && ret > 0 && ret <= count;
    int trace = __atomic_load_n(&diagnosticsActive, __ATOMIC_RELAXED);
    uint8_t raw[4] = {0};
    SceCtrlData *sample = valid ? &ctrl[ret - 1] : NULL;
    if (sample) {
        if (trace) memcpy(raw, (uint8_t *)sample + 12, sizeof(raw));
        if (port == 0) sampleCenter(sample);
        for (int i = 0; i < ret; i++) patchData((uint8_t *)&ctrl[i]);
    }
    if (trace && !__sync_lock_test_and_set(&hookTraceLock, 1)) {
        HookSnapshot *entry = &hookTrace[hook];
        entry->calls++;
        entry->port = port;
        entry->result = ret;
        entry->count = count;
        if (sample) {
            entry->valid++;
            entry->timestamp = sample->timeStamp;
            memcpy(entry->raw, raw, sizeof(raw));
            memcpy(entry->output, (uint8_t *)sample + 12, sizeof(entry->output));
        }
        __sync_lock_release(&hookTraceLock);
    }
}

static void appendDiagnostic(char batch[4096], size_t *used, const char *line) {
    size_t length = strlen(line);
    if (*used + length >= 4096) {
        logBoot(batch, 0);
        *used = 0;
    }
    memcpy(batch + *used, line, length + 1);
    *used += length;
}

static int writeDiagnostics(SceSize argc, void *args) {
    unsigned logged = 0;
    unsigned loggedRound = 0;
    unsigned lastCalls[2] = {0, 0};
    size_t used = 0;
    char batch[4096];
    char line[224];
    logBoot("calibration diagnostics started\n", 0);
    for (unsigned tick = 1; tick <= 1200; tick++) {
        ksceKernelDelayThread(50000);
        if (__atomic_load_n(&diagnosticsStop, __ATOMIC_RELAXED)) break;
        unsigned samples = __atomic_load_n(&centerSamples, __ATOMIC_ACQUIRE);
        CalibrationSample pending[GUIDED_SAMPLES];
        uint8_t loggedCenters[4], loggedZones[4];
        unsigned first = 0, count = 0;
        int newRound = 0;
        if (!__sync_lock_test_and_set(&centerSamplingLock, 1)) {
            samples = __atomic_load_n(&centerSamples, __ATOMIC_RELAXED);
            if (calibrationRound != loggedRound) {
                loggedRound = calibrationRound;
                logged = 0;
                newRound = 1;
            }
            first = logged;
            count = samples - logged;
            memcpy(pending, calibrationTrace + logged, count * sizeof(*pending));
            memcpy(loggedCenters, centers, sizeof(loggedCenters));
            memcpy(loggedZones, axisDeadZones, sizeof(loggedZones));
            logged = samples;
            __sync_lock_release(&centerSamplingLock);
        }
        if (newRound) appendDiagnostic(batch, &used, "guided recalibration started\n");
        for (unsigned i = 0; i < count; i++) {
            const CalibrationSample *sample = &pending[i];
            unsigned number = first + i + 1;
            snprintf(line, sizeof(line), "sample %u stamp=%08x%08x raw=%u,%u,%u,%u\n",
                number, (unsigned)(sample->timestamp >> 32), (unsigned)sample->timestamp,
                (unsigned)sample->axes[0], (unsigned)sample->axes[1],
                (unsigned)sample->axes[2], (unsigned)sample->axes[3]);
            appendDiagnostic(batch, &used, line);
            if (number == requiredSamples) {
                snprintf(line, sizeof(line), "calibration complete, centres=%u,%u,%u,%u axis dead zones=%u,%u,%u,%u\n",
                    (unsigned)loggedCenters[0], (unsigned)loggedCenters[1],
                    (unsigned)loggedCenters[2], (unsigned)loggedCenters[3],
                    (unsigned)loggedZones[0], (unsigned)loggedZones[1],
                    (unsigned)loggedZones[2], (unsigned)loggedZones[3]);
                appendDiagnostic(batch, &used, line);
            }
        }
        HookSnapshot snapshots[2];
        if (!__sync_lock_test_and_set(&hookTraceLock, 1)) {
            memcpy(snapshots, hookTrace, sizeof(snapshots));
            __sync_lock_release(&hookTraceLock);
            for (unsigned i = 0; i < 2; i++) {
                const HookSnapshot *entry = &snapshots[i];
                if (entry->calls == lastCalls[i] && tick % 40 != 0) continue;
                lastCalls[i] = entry->calls;
                snprintf(line, sizeof(line),
                    "%ums %s samples=%u calls=%u valid=%u last port=%d ret=%d count=%d last valid stamp=%08x%08x raw=%u,%u,%u,%u out=%u,%u,%u,%u\n",
                    tick * 50, i == 0 ? "peek" : "read", samples, entry->calls, entry->valid,
                    entry->port, entry->result, entry->count,
                    (unsigned)(entry->timestamp >> 32), (unsigned)entry->timestamp,
                    (unsigned)entry->raw[0], (unsigned)entry->raw[1], (unsigned)entry->raw[2], (unsigned)entry->raw[3],
                    (unsigned)entry->output[0], (unsigned)entry->output[1], (unsigned)entry->output[2], (unsigned)entry->output[3]);
                appendDiagnostic(batch, &used, line);
            }
        }
        if (used && tick % 20 == 0) {
            logBoot(batch, 0);
            used = 0;
        }
    }
    __atomic_store_n(&diagnosticsActive, 0, __ATOMIC_RELAXED);
    if (used) logBoot(batch, 0);
    return 0;
}

static int parseConfig(const char *buffer, Config *result) {
    Config parsed;
    char extra;
    int fields = sscanf(buffer,
        " l=%3u,%3u,%c,s=%3u,%3u;r=%3u,%3u,%c,s=%3u,%3u;%c;d=%3u %c",
        &parsed.leftInner, &parsed.leftOuter, &parsed.leftRescale,
        &parsed.leftSlowRange, &parsed.leftSlowMax, &parsed.rightInner,
        &parsed.rightOuter, &parsed.rightRescale, &parsed.rightSlowRange,
        &parsed.rightSlowMax, &parsed.wide, &parsed.diagonal, &extra);
    if (fields != 12 ||
        (parsed.leftRescale != 'y' && parsed.leftRescale != 'n') ||
        (parsed.rightRescale != 'y' && parsed.rightRescale != 'n') ||
        (parsed.wide != 'y' && parsed.wide != 'n') ||
        parsed.leftInner > 999 || parsed.leftOuter > 999 ||
        parsed.leftSlowRange > 999 || parsed.leftSlowMax > 999 ||
        parsed.rightInner > 999 || parsed.rightOuter > 999 ||
        parsed.rightSlowRange > 999 || parsed.rightSlowMax > 999 ||
        parsed.diagonal > 999) return 0;
    *result = parsed;
    return 1;
}

static void loadConfig(void) {
    char buffer[64];
    config = defaultConfig;
    guidedCalibration = 0;
    unsigned source;
    SceUID fd = -1;
    for (source = 0; source < sizeof(configPaths) / sizeof(configPaths[0]); source++) {
        fd = ksceIoOpen(configPaths[source], SCE_O_RDONLY, 0);
        if (fd >= 0) break;
    }
    int loaded = 0;
    if (fd >= 0) {
        char message[80];
        snprintf(message, sizeof(message), "config: %s\n", configPaths[source]);
        logBoot(message, 0);
        int bytes = ksceIoRead(fd, buffer, sizeof(buffer));
        ksceIoClose(fd);
        if (bytes > 0 && bytes < sizeof(buffer) && !memchr(buffer, 0, bytes)) {
            buffer[bytes] = '\0';
            const char *token = buffer + strspn(buffer, " \t\r\n");
            const char guided[] = "cal=guided";
            size_t length = sizeof(guided) - 1;
            guidedCalibration = strncmp(token, guided, length) == 0 &&
                token[length + strspn(token + length, " \t\r\n")] == '\0';
            if (!guidedCalibration) loaded = parseConfig(buffer, &config);
        }
    }
    adaptiveCalibration = !loaded;
    requiredSamples = guidedCalibration ? GUIDED_SAMPLES : STARTUP_SAMPLES;
    patchFuncLeft = config.leftRescale == 'y' ? rescaleAnalogs : deadzoneAnalogs;
    patchFuncRight = config.rightRescale == 'y' ? rescaleAnalogs : deadzoneAnalogs;
    logBoot(guidedCalibration ? "using guided calibration\n" :
        loaded ? "custom config loaded\n" : "using adaptive defaults\n", 0);
}

static int installHook(uint32_t nid, const void *func) {
    char message[64];
    snprintf(message, sizeof(message), "installing SceCtrl hook %08x\n", nid);
    logBoot(message, 0);
    SceUID hook = taiHookFunctionExportForKernel(KERNEL_PID,
        &refs[current_hook], "SceCtrl", TAI_ANY_LIBRARY, nid, func);
    snprintf(message, sizeof(message), "SceCtrl hook %08x returned %08x\n",
        nid, (unsigned)hook);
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

int ksceCtrlSetSamplingMode_patched(SceCtrlPadInputMode mode) {
    if (mode == SCE_CTRL_MODE_ANALOG) mode = SCE_CTRL_MODE_ANALOG_WIDE;
    return TAI_CONTINUE(int, refs[2], mode);
}

int ksceCtrlPeekBufferPositive_patched(int port, SceCtrlData *ctrl, int count) {
    int ret = TAI_CONTINUE(int, refs[0], port, ctrl, count);
    processController(0, port, ctrl, count, ret);
    return ret;
}

int ksceCtrlReadBufferPositive_patched(int port, SceCtrlData *ctrl, int count) {
    int ret = TAI_CONTINUE(int, refs[1], port, ctrl, count);
    processController(1, port, ctrl, count, ret);
    return ret;
}

int _start(SceSize argc, const void *args) __attribute__((weak, alias("module_start")));
int module_start(SceSize argc, const void *args) {
    SceIoStat stat;
    if (ksceIoGetstat("ur0:tai/Happysticks/Happysticks.skprx", &stat) >= 0) {
        bootLogPath = "ur0:tai/Happysticks/boot.log";
    } else {
        ksceIoMkdir("ux0:Happysticks", 0777);
    }
    logBoot("module_start\n", 1);
    loadConfig();

    if (!installHook(0xEA1D3A34, ksceCtrlPeekBufferPositive_patched) ||
        !installHook(0x9B96A1AA, ksceCtrlReadBufferPositive_patched) ||
        (config.wide == 'y' &&
         !installHook(0x80F5E418, ksceCtrlSetSamplingMode_patched))) {
        if (releaseHooks()) {
            logBoot("hook setup failed, released installed hooks\n", 0);
            return SCE_KERNEL_START_FAILED;
        }
        logBoot("hook release failed, keeping module resident\n", 0);
        return SCE_KERNEL_START_SUCCESS;
    }
    logBoot("startup complete\n", 0);
    diagnosticThread = ksceKernelCreateThread("HappysticksLog", writeDiagnostics,
        0x10000100, 0x4000, 0, 0, NULL);
    if (diagnosticThread < 0) {
        logBoot("diagnostic thread creation failed\n", 0);
    } else {
        __atomic_store_n(&diagnosticsActive, 1, __ATOMIC_RELAXED);
        if (ksceKernelStartThread(diagnosticThread, 0, NULL) < 0) {
            __atomic_store_n(&diagnosticsActive, 0, __ATOMIC_RELAXED);
            ksceKernelDeleteThread(diagnosticThread);
            diagnosticThread = -1;
            logBoot("diagnostic thread start failed\n", 0);
        }
    }
    return SCE_KERNEL_START_SUCCESS;
}

int module_stop(SceSize argc, const void *args) {
    if (diagnosticThread >= 0) {
        __atomic_store_n(&diagnosticsStop, 1, __ATOMIC_RELAXED);
        SceUInt timeout = 1000000;
        if (ksceKernelWaitThreadEnd(diagnosticThread, NULL, &timeout) < 0 ||
            ksceKernelDeleteThread(diagnosticThread) < 0) return SCE_KERNEL_STOP_CANCEL;
        diagnosticThread = -1;
    }
    return releaseHooks() ? SCE_KERNEL_STOP_SUCCESS : SCE_KERNEL_STOP_CANCEL;
}
