/*
 * Copyright (C) 2026 The LineageOS Project
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#pragma once

#include <unistd.h>

namespace compat {

// Android 8.1 and Android 10 both lay Fence out as:
//   offset 0: LightRefBase<Fence>::mCount (int32_t)
//   offset 4: fence file descriptor (int / base::unique_fd)
// Android 10 made Fence::~Fence() inline and stopped exporting it from libui,
// while the 8.1 MTK OMX and KPOC charger blobs still import the destructor.
// Close the fd here (and invalidate it so a second destructor call cannot
// double-close) instead of leaking it.
inline void destroyLegacyFence(void* self) {
    if (self == nullptr) {
        return;
    }

    int* fields = static_cast<int*>(self);
    const int fd = fields[1];
    if (fd >= 0) {
        ::close(fd);
        fields[1] = -1;
    }
}

}  // namespace compat
