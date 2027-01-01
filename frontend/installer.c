#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "installer.h"
#include "tai_config.h"

#define VITA_ENOENT ((int32_t)0x80010002u)
#define CONFIG_LIMIT (64 * 1024)
#define PLUGIN_LIMIT (1024 * 1024)
#define CALIBRATION_PATH HAPPYSTICKS_INSTALL_DIR "/Happysticks.cfg"

enum { FILE_ERROR = -1, FILE_MISSING, FILE_REGULAR, FILE_DIRECTORY };

static int fileState(const char *path) {
    SceIoStat stat;
    int result = sceIoGetstat(path, &stat);
    if (result == VITA_ENOENT) return FILE_MISSING;
    if (result < 0) return FILE_ERROR;
    if (SCE_S_ISREG(stat.st_mode)) return FILE_REGULAR;
    return SCE_S_ISDIR(stat.st_mode) ? FILE_DIRECTORY : FILE_ERROR;
}

static int ensureDirectory(const char *path) {
    int state = fileState(path);
    return state == FILE_DIRECTORY ||
        (state == FILE_MISSING && sceIoMkdir(path, 0777) >= 0);
}

static int readFile(const char *path, char *data, size_t capacity) {
    SceUID file = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (file < 0) return -1;

    size_t size = 0;
    int read = 0;
    while (size < capacity && (read = sceIoRead(file, data + size, capacity - size)) > 0)
        size += read;
    int closed = sceIoClose(file);
    return read == 0 && size < capacity && closed >= 0 ? (int)size : -1;
}

static int recoverFile(const char *path) {
    int state = fileState(path);
    if (state != FILE_MISSING) return state;
    char backup[96];
    snprintf(backup, sizeof(backup), "%s.happysticks.bak", path);
    int previous = fileState(backup);
    if (previous == FILE_MISSING) return FILE_MISSING;
    return previous == FILE_REGULAR && sceIoRename(backup, path) >= 0 ? FILE_REGULAR : FILE_ERROR;
}

static int replaceFile(const char *path, const char *data, size_t length, int exists) {
    char staged[96], backup[96];
    snprintf(staged, sizeof(staged), "%s.happysticks.tmp", path);
    snprintf(backup, sizeof(backup), "%s.happysticks.bak", path);
    SceUID file = sceIoOpen(staged, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (file < 0) return 0;

    size_t offset = 0;
    while (offset < length) {
        int written = sceIoWrite(file, data + offset, length - offset);
        if (written <= 0) break;
        offset += written;
    }
    int synced = offset == length && sceIoSyncByFd(file, 0) >= 0;
    int closed = sceIoClose(file);
    if (!synced || closed < 0) goto failed;

    if (exists) {
        int removed = sceIoRemove(backup);
        if ((removed < 0 && removed != VITA_ENOENT) || sceIoRename(path, backup) < 0)
            goto failed;
    }
    if (sceIoRename(staged, path) >= 0) return 1;
    if (exists) sceIoRename(backup, path);

failed:
    sceIoRemove(staged);
    return 0;
}

static int keepCalibration(void) {
    int current = fileState(CALIBRATION_PATH);
    if (current == FILE_REGULAR) return 1;
    if (current != FILE_MISSING) return 0;
    int recovery = fileState(HAPPYSTICKS_INSTALL_DIR "/Happysticks.bak");
    if (recovery == FILE_REGULAR) return 1;
    if (recovery != FILE_MISSING) return 0;

    const char *sources[] = {
        HAPPYSTICKS_INSTALL_DIR "/calibration.cfg",
        "ux0:Happysticks/Happysticks.cfg",
        "ux0:Happysticks/calibration.cfg",
    };
    for (unsigned i = 0; i < sizeof(sources) / sizeof(sources[0]); i++) {
        char data[64];
        SceIoStat stat;
        int result = sceIoGetstat(sources[i], &stat);
        if (result == VITA_ENOENT) continue;
        if (result < 0 || !SCE_S_ISREG(stat.st_mode)) return 0;
        if (stat.st_size >= (SceOff)sizeof(data)) continue;
        int length = readFile(sources[i], data, sizeof(data));
        if (length < 0) return 0;
        if (length >= 5 && memcmp(data, "HSC1 ", 5) == 0)
            return replaceFile(CALIBRATION_PATH, data, length, 0);
    }
    return 1;
}

static int installBinary(void) {
    int installed = recoverFile(HAPPYSTICKS_PLUGIN_PATH);
    if (installed < 0 || installed == FILE_DIRECTORY) return 0;

    char *bundled = malloc(PLUGIN_LIMIT + 1);
    if (!bundled) return 0;
    int length = readFile("app0:module/Happysticks.skprx", bundled, PLUGIN_LIMIT + 1);
    int success = 0;
    if (length >= 4 && memcmp(bundled, "SCE\0", 4) == 0) {
        if (installed == FILE_REGULAR) {
            char *current = malloc((size_t)length + 1);
            if (!current) {
                free(bundled);
                return 0;
            }
            int oldLength = readFile(HAPPYSTICKS_PLUGIN_PATH, current, (size_t)length + 1);
            success = oldLength == length && memcmp(bundled, current, length) == 0;
            free(current);
        }
        if (!success)
            success = replaceFile(HAPPYSTICKS_PLUGIN_PATH, bundled, length, installed == FILE_REGULAR);
    }
    free(bundled);
    return success;
}

static int installConfig(const char *path, int exists) {
    char *input = malloc(CONFIG_LIMIT + 1);
    char *output = malloc(CONFIG_LIMIT + TAI_CONFIG_EXTRA);
    int success = 0;
    if (input && output) {
        int length = exists ? readFile(path, input, CONFIG_LIMIT + 1) : 0;
        if (length >= 0 && !memchr(input, '\0', length)) {
            size_t updated = updateTaiConfig(input, length, output);
            success = ((size_t)length == updated && memcmp(input, output, updated) == 0) ||
                replaceFile(path, output, updated, exists);
        }
    }
    free(output);
    free(input);
    return success;
}

const char *installPlugin(void) {
    const char *ur0Config = "ur0:tai/config.txt";
    const char *ux0Config = "ux0:tai/config.txt";

    if (!ensureDirectory("ur0:tai") || !ensureDirectory(HAPPYSTICKS_INSTALL_DIR))
        return "Could not write to ur0:tai. Check unsafe homebrew settings.";
    int ur0 = recoverFile(ur0Config);
    int ux0 = recoverFile(ux0Config);
    if (ur0 < 0 || ur0 == FILE_DIRECTORY || ux0 < 0)
        return "Could not read the taiHEN configuration.";
    if (!keepCalibration()) return "Could not preserve the saved calibration.";
    if (!installBinary()) return "Could not install the kernel plugin.";
    if ((ur0 == FILE_REGULAR || ux0 != FILE_REGULAR) && !installConfig(ur0Config, ur0 == FILE_REGULAR))
        return "Could not update ur0:tai/config.txt.";
    if (ux0 == FILE_REGULAR && !installConfig(ux0Config, 1))
        return "Could not update ux0:tai/config.txt.";
    if (sceIoSync("ur0:", 0) < 0 || (ux0 == FILE_REGULAR && sceIoSync("ux0:", 0) < 0))
        return "Plugin installed. Storage sync failed. Retry before rebooting.";
    return NULL;
}
