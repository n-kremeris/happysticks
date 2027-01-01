/*
 * Stick plot adapted from VitaDoctor's src/tab_analog.c and src/gui.c.
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. A copy is included in LICENSE-MPL-2.0.txt.
 */
#include "stick_plot.h"

#include <math.h>
#include <stdio.h>

#define PANEL RGBA8(27, 38, 49, 255)
#define GRID RGBA8(83, 102, 116, 255)
#define SUBGRID RGBA8(56, 73, 86, 255)
#define TEXT RGBA8(240, 245, 248, 255)
#define MUTED RGBA8(173, 190, 202, 255)

static void drawCircleOutline(float cx, float cy, float radius, unsigned color) {
    const unsigned segments = 48;
    float x = cx + radius;
    float y = cy;
    for (unsigned i = 1; i <= segments; i++) {
        float angle = i * (6.28318530718f / segments);
        float nextX = cx + cosf(angle) * radius;
        float nextY = cy + sinf(angle) * radius;
        vita2d_draw_line(x, y, nextX, nextY, color);
        x = nextX;
        y = nextY;
    }
}

void drawStickPlot(vita2d_pgf *font, int x, int y, const char *title,
    const uint8_t *axes, int center, unsigned color) {
    const float cx = x + 92;
    const float cy = y + 72;
    const float radius = 56;

    vita2d_draw_rectangle(x, y, 442, 144, PANEL);
    drawCircleOutline(cx, cy, radius, GRID);
    drawCircleOutline(cx, cy, radius * 0.5f, SUBGRID);
    vita2d_draw_line(cx - radius, cy, cx + radius, cy, GRID);
    vita2d_draw_line(cx, cy - radius, cx, cy + radius, GRID);
    vita2d_pgf_draw_text(font, x + 184, y + 58, TEXT, 1.16f, title);

    if (axes) {
        float dx = (axes[0] - center) * radius / 128.0f;
        float dy = (axes[1] - center) * radius / 128.0f;
        vita2d_draw_line(cx, cy, cx + dx, cy + dy, color);
        vita2d_draw_fill_circle(cx + dx, cy + dy, 5, color);
        char values[48];
        snprintf(values, sizeof(values), "X %3u     Y %3u", (unsigned)axes[0], (unsigned)axes[1]);
        vita2d_pgf_draw_text(font, x + 184, y + 96, color, 1.18f, values);
    } else {
        vita2d_pgf_draw_text(font, x + 184, y + 96, MUTED, 1.0f, "No sample");
    }
}
