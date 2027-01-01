#include <psp2/ctrl.h>
#include <psp2/kernel/modulemgr.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/power.h>
#include <stdio.h>
#include "bridge.h"
#include "installer.h"
#include "stick_plot.h"

#define BACKGROUND RGBA8(16, 24, 33, 255)
#define TEXT RGBA8(240, 245, 248, 255)
#define MUTED RGBA8(173, 190, 202, 255)
#define RAW RGBA8(255, 193, 115, 255)
#define ADJUSTED RGBA8(118, 231, 197, 255)

typedef enum { LIVE, CAPTURE, PREVIEW, SAVING, INSTALL, REBOOTING } Screen;

int main(void) {
    if (vita2d_init() < 0) return 1;
    vita2d_pgf *font = vita2d_load_default_pgf();
    if (!font) {
        vita2d_fini();
        return 1;
    }
    vita2d_set_clear_color(BACKGROUND);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);

    HappysticksConnection connection = {0};
    HappysticksConnection *connectionOutput = &connection;
    SceUID bridge = sceKernelLoadStartModule("app0:module/HappysticksBridge.suprx",
        sizeof(connectionOutput), &connectionOutput, 0, NULL, NULL);

    const char *directions[CAPTURE_COUNT] = {"left", "up", "right", "down"};
    CalibrationCapture captures = {0};
    Calibration proposed;
    Screen screen = LIVE;
    uint32_t lastButtons = 0;
    const char *notice = NULL;

    for (;;) {
        SceCtrlData pad = {0};
        int hasPad = sceCtrlPeekBufferPositive(0, &pad, 1) == 1;
        uint32_t pressed = pad.buttons & ~lastButtons;
        if (hasPad) lastButtons = pad.buttons;
        if (pressed & SCE_CTRL_START) break;

        StickSnapshot sample = {0};
        int connected = bridge >= 0 && connection.getSnapshot && connection.saveMapping &&
            connection.getSnapshot(&sample) == HAPPYSTICKS_BRIDGE_V1;
        int hasRaw = connected && sample.timestamp != 0;
        const uint8_t fallback[4] = {pad.lx, pad.ly, pad.rx, pad.ry};
        const uint8_t *before = hasRaw ? sample.raw : NULL;
        if (!connected && hasPad) before = fallback;
        const uint8_t *after = hasRaw ? sample.adjusted : NULL;

        int requestReboot = 0;
        if (screen == INSTALL) {
            if (pressed & SCE_CTRL_CIRCLE) {
                screen = LIVE;
            } else if (pressed & SCE_CTRL_CROSS) {
                notice = installPlugin();
                screen = notice ? LIVE : REBOOTING;
                requestReboot = !notice;
            }
        } else if (screen == REBOOTING) {
            requestReboot = (pressed & SCE_CTRL_CROSS) != 0;
        } else if (screen == LIVE && (pressed & SCE_CTRL_SQUARE) && sample.saveStatus != SAVE_PENDING) {
            screen = INSTALL;
            notice = NULL;
        } else if (screen == SAVING && connected && sample.saveStatus == SAVE_DONE) {
            screen = LIVE;
            notice = "Calibration saved and applied.";
        } else if (screen == SAVING && connected && sample.saveStatus == SAVE_FAILED) {
            screen = PREVIEW;
            notice = "Save failed. Press X to retry or Circle to cancel.";
        } else if ((pressed & SCE_CTRL_CIRCLE) && (screen == CAPTURE || screen == PREVIEW)) {
            screen = LIVE;
            notice = "Calibration cancelled.";
        } else if ((pressed & SCE_CTRL_CROSS) && hasRaw && screen != SAVING) {
            notice = NULL;
            if (screen == LIVE) {
                captures = (CalibrationCapture){0};
                screen = CAPTURE;
            } else if (screen == CAPTURE) {
                startCapture(&captures, sample.timestamp);
            } else if (connection.saveMapping(&proposed) == HAPPYSTICKS_BRIDGE_V1) {
                screen = SAVING;
            } else {
                notice = "Could not start saving. Press X to retry or Circle to cancel.";
            }
        }

        if (screen == CAPTURE && hasRaw) {
            captureSample(&captures, sample.timestamp, sample.raw);
            if (finishCapture(&captures, &proposed)) screen = PREVIEW;
        }
        uint8_t preview[4];
        int showPreview = screen == PREVIEW || screen == SAVING;
        if (showPreview && hasRaw) {
            applyCalibration(preview, sample.raw, &proposed);
            after = preview;
        }

        char progress[110];
        const char *status;
        const char *controls = "Start   Exit";
        if (screen == INSTALL) {
            status = "Install the bundled Happysticks kernel plugin and restart the Vita?";
            controls = "X   Install + Reboot     Circle   Cancel";
        } else if (screen == REBOOTING) {
            status = "Plugin installed. Restarting the Vita...";
            controls = "X   Retry reboot     Start   Exit";
        } else if (screen == SAVING) {
            status = "Saving calibration...";
        } else if (!connected) {
            status = notice ? notice : "Happysticks kernel plugin is unavailable.";
            controls = screen == LIVE ? "Square   Install + Reboot     Start   Exit" :
                "Circle   Cancel     Start   Exit";
        } else if (!hasRaw) {
            status = "Waiting for a controller sample...";
            controls = screen == LIVE ? "Square   Install + Reboot     Start   Exit" :
                "Circle   Cancel     Start   Exit";
        } else if (screen == CAPTURE) {
            unsigned step = captures.count / SAMPLES_PER_CAPTURE;
            if (captures.recording) {
                snprintf(progress, sizeof(progress), "Capture %u of %u. Keep both sticks released.",
                    step + 1, CAPTURE_COUNT);
            } else {
                snprintf(progress, sizeof(progress), "Capture %u of %u. Move both sticks %s, then release.",
                    step + 1, CAPTURE_COUNT, directions[step]);
            }
            status = progress;
            controls = captures.recording ? "Circle   Cancel     Start   Exit" :
                "X   Capture     Circle   Cancel     Start   Exit";
        } else if (screen == PREVIEW) {
            status = notice ? notice : "Move both sticks to check the preview before saving.";
            controls = "X   Save and apply     Circle   Cancel     Start   Exit";
        } else {
            if (notice) {
                status = notice;
            } else if (sample.saveStatus == SAVE_PENDING) {
                status = "Saving calibration...";
            } else if (sample.saveStatus == SAVE_FAILED) {
                status = "Last calibration save failed.";
            } else {
                status = sample.calibrated ? "Saved calibration active." :
                    "No saved calibration. Input passes through.";
            }
            controls = sample.saveStatus == SAVE_PENDING ? "Start   Exit" :
                "X   Calibrate     Square   Install + Reboot     Start   Exit";
        }

        vita2d_start_drawing();
        vita2d_clear_screen();
        vita2d_pgf_draw_text(font, 28, 49, TEXT, 1.6f, "Happysticks");
        vita2d_pgf_draw_text(font, 28, 92, RAW, 1.22f,
            connected ? "Before adjustment" : "Controller input");
        vita2d_pgf_draw_text(font, 490, 92, ADJUSTED, 1.22f,
            showPreview ? "After adjustment (preview)" : "After adjustment");

        drawStickPlot(font, 28, 110, "Left stick", before, 128, RAW);
        drawStickPlot(font, 28, 266, "Right stick", before ? before + 2 : NULL, 128, RAW);
        drawStickPlot(font, 490, 110, "Left stick", after, 127, ADJUSTED);
        drawStickPlot(font, 490, 266, "Right stick", after ? after + 2 : NULL, 127, ADJUSTED);

        vita2d_pgf_draw_text(font, 28, 455, TEXT, 1.12f, status);
        vita2d_pgf_draw_text(font, 28, 504, MUTED, 1.0f, controls);
        vita2d_end_drawing();
        vita2d_swap_buffers();
        if (requestReboot) scePowerRequestColdReset();
    }

    vita2d_wait_rendering_done();
    vita2d_free_pgf(font);
    vita2d_fini();
    sceKernelExitProcess(0);
    return 0;
}
