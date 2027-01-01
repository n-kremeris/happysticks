#include <assert.h>
#include <string.h>
#include "frontend/tai_config.h"

static void check(const char *source, const char *expected) {
    char updated[1024], again[1024];
    size_t length = updateTaiConfig(source, strlen(source), updated);
    assert(length == strlen(expected) && memcmp(updated, expected, length) == 0);
    assert(updateTaiConfig(updated, length, again) == length);
    assert(memcmp(updated, again, length) == 0);
}

int main(void) {
    check("", "*KERNEL\n" HAPPYSTICKS_PLUGIN_PATH "\n");
    check("*main\nur0:tai/shell.suprx",
        "*main\nur0:tai/shell.suprx\n*KERNEL\n" HAPPYSTICKS_PLUGIN_PATH "\n");
    check("# keep this\r\n*KERNEL\r\nur0:tai/yamt_helper.skprx\r\n*main\r\nur0:tai/shell.suprx\r\n"
        "*KERNEL\r\nux0:Happysticks/Happysticks.skprx\r\nur0:tai/other.skprx",
        "# keep this\r\n*KERNEL\r\nur0:tai/yamt_helper.skprx\r\n" HAPPYSTICKS_PLUGIN_PATH "\r\n"
        "*main\r\nur0:tai/shell.suprx\r\n*KERNEL\r\nur0:tai/other.skprx");
    check("*KERNEL\n# ux0:Happysticks/Happysticks.skprx\n"
        "ux0:/Happysticks/HAPPYSTICKS.SKPRX # my note\n" HAPPYSTICKS_PLUGIN_PATH "\n",
        "*KERNEL\n# ux0:Happysticks/Happysticks.skprx\n" HAPPYSTICKS_PLUGIN_PATH " # my note\n");
    check("*KERNEL", "*KERNEL\n" HAPPYSTICKS_PLUGIN_PATH "\n");
    check("*main\nux0:Happysticks/Happysticks.skprx\n*ALL\nux0:other.suprx\n",
        "*main\n*ALL\nux0:other.suprx\n*KERNEL\n" HAPPYSTICKS_PLUGIN_PATH "\n");
    check("*KERNEL\n" HAPPYSTICKS_PLUGIN_PATH, "*KERNEL\n" HAPPYSTICKS_PLUGIN_PATH);
}
