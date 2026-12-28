#pragma once
#include <stdint.h>

// NV097_SET_SURFACE_FORMAT encodes a sample grid, independent of the
// presentation scale. The guest resolves this storage as an ordinary texture.
static inline uint32_t sample_columns(uint32_t format) {
    uint32_t mode = (format >> 12) & 15u;
    return mode == 1 || mode == 2 ? 2u : 1u;
}

static inline uint32_t sample_rows(uint32_t format) {
    return ((format >> 12) & 15u) == 2 ? 2u : 1u;
}

// The SDK's clip helpers take exclusive bounds in logical pixels.
static inline int sample_box(uint32_t format, uint32_t box[4], int valid) {
    if (!valid) return 0;
    box[0] *= sample_columns(format);
    box[2] *= sample_columns(format);
    box[1] *= sample_rows(format);
    box[3] *= sample_rows(format);
    return 1;
}
