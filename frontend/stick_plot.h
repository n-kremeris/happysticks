#ifndef HAPPYSTICKS_STICK_PLOT_H
#define HAPPYSTICKS_STICK_PLOT_H

#include <stdint.h>
#include <vita2d.h>

void drawStickPlot(vita2d_pgf *font, int x, int y, const char *title,
    const uint8_t *axes, int center, unsigned color);

#endif
