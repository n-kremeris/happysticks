#include "tai_config.h"

#include <string.h>
#include <strings.h>

static const char pluginName[] = "Happysticks.skprx";
static const char pluginPath[] = HAPPYSTICKS_PLUGIN_PATH;
static const char kernelHeader[] = "*KERNEL";

size_t updateTaiConfig(const char *input, size_t length, char *output) {
    const char *firstNewline = memchr(input, '\n', length);
    const char *newline = firstNewline && firstNewline > input && firstNewline[-1] == '\r' ? "\r\n" : "\n";
    size_t newlineLength = strlen(newline);
    const char *end = input + length;
    size_t used = 0, insertAt = 0;
    int inFirstKernel = 0, foundKernel = 0, registered = 0;

    for (const char *line = input; line < end;) {
        const char *lineEnd = memchr(line, '\n', end - line);
        const char *next = lineEnd ? lineEnd + 1 : end;
        if (!lineEnd) lineEnd = end;
        const char *first = line;
        const char *last = memchr(line, '#', lineEnd - line);
        if (!last) last = lineEnd;
        while (first < last && (*first == ' ' || *first == '\t')) first++;
        while (last > first && (last[-1] == ' ' || last[-1] == '\t' || last[-1] == '\r')) last--;
        size_t content = last - first;

        if (content && *first == '*') {
            inFirstKernel = !foundKernel && content == sizeof(kernelHeader) - 1 &&
                memcmp(first, kernelHeader, content) == 0;
            foundKernel |= inFirstKernel;
        }

        size_t nameLength = sizeof(pluginName) - 1;
        char separator = content > nameLength ? *(last - nameLength - 1) : '\0';
        if ((separator == '/' || separator == ':') && *first != '*' &&
            strncasecmp(last - nameLength, pluginName, nameLength) == 0) {
            if (inFirstKernel && !registered) {
                memcpy(output + used, pluginPath, sizeof(pluginPath) - 1);
                used += sizeof(pluginPath) - 1;
                memcpy(output + used, last, next - last);
                used += next - last;
                registered = 1;
            }
        } else {
            memcpy(output + used, line, next - line);
            used += next - line;
        }
        if (inFirstKernel) insertAt = used;
        line = next;
    }

    if (!registered) {
        if (!foundKernel) insertAt = used;
        char entry[TAI_CONFIG_EXTRA];
        size_t added = 0;
        if (insertAt && output[insertAt - 1] != '\n') {
            memcpy(entry + added, newline, newlineLength);
            added += newlineLength;
        }
        if (!foundKernel) {
            memcpy(entry + added, kernelHeader, sizeof(kernelHeader) - 1);
            added += sizeof(kernelHeader) - 1;
            memcpy(entry + added, newline, newlineLength);
            added += newlineLength;
        }
        memcpy(entry + added, pluginPath, sizeof(pluginPath) - 1);
        added += sizeof(pluginPath) - 1;
        memcpy(entry + added, newline, newlineLength);
        added += newlineLength;
        memmove(output + insertAt + added, output + insertAt, used - insertAt);
        memcpy(output + insertAt, entry, added);
        used += added;
    }

    return used;
}
