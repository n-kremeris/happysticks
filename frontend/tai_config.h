#ifndef HAPPYSTICKS_TAI_CONFIG_H
#define HAPPYSTICKS_TAI_CONFIG_H

#include <stddef.h>

#define HAPPYSTICKS_INSTALL_DIR "ur0:tai/Happysticks"
#define HAPPYSTICKS_PLUGIN_PATH HAPPYSTICKS_INSTALL_DIR "/Happysticks.skprx"
#define TAI_CONFIG_EXTRA 64

/* output holds length + TAI_CONFIG_EXTRA bytes. */
size_t updateTaiConfig(const char *input, size_t length, char *output);

#endif
