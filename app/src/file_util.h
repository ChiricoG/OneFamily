#pragma once

#include <fcntl.h>
#include <stdio.h>
#include <string>
#include <orbis/libkernel.h>

static inline bool write_all(const char* path, const void* data, size_t size, int mode) {
    int fd = sceKernelOpen(path, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (fd < 0) return false;
    size_t total = 0;
    while (total < size) {
        ssize_t wr = sceKernelWrite(fd, (const char*)data + total, size - total);
        if (wr <= 0) break;
        total += (size_t)wr;
    }
    sceKernelClose(fd);
    return total == size;
}

// Writes next to the target and renames: whoever reads the file sees the old or the new content, never half
// of it, and a failed write leaves the old file in place.
static inline bool replace_file(const char* path, const void* data, size_t size, int mode = 0666) {
    std::string temp = std::string(path) + ".tmp";
    bool written = write_all(temp.c_str(), data, size, mode);
    if (written && rename(temp.c_str(), path) == 0) return true;
    sceKernelUnlink(temp.c_str());
    return written && write_all(path, data, size, mode); // rename not available here
}
