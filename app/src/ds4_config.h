#pragma once

#include "file_util.h"
#include "onefamily_ds4.h"

#include <vector>

// The settings of the original DualShock 4 (include/onefamily_ds4.h). No file = everything off
static inline void load_ds4_config(OfDs4Config& config) {
    std::vector<char> text(OF_DS4_MAX_FILE, '\0');
    int fd = sceKernelOpen(OF_DS4_FILE, O_RDONLY, 0);
    if (fd < 0) fd = sceKernelOpen(OF_DS4_USER_FILE, O_RDONLY, 0);
    if (fd >= 0) {
        size_t total = 0;
        while (total < text.size() - 1) {
            ssize_t n = sceKernelRead(fd, &text[total], text.size() - 1 - total);
            if (n <= 0) break;
            total += (size_t)n;
        }
        sceKernelClose(fd);
    }
    of_ds4_parse(&config, &text[0]);
}

static inline bool save_ds4_config(const OfDs4Config& config) {
    std::vector<char> text(OF_DS4_MAX_FILE, '\0');
    int size = of_ds4_print(&config, &text[0], (int)text.size());
    if (size <= 0) return false;
    bool a = replace_file(OF_DS4_FILE, &text[0], (size_t)size), b = replace_file(OF_DS4_USER_FILE, &text[0], (size_t)size);
    return a || b;
}
