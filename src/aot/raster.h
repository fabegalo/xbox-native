#pragma once

#include <stdint.h>

// A single owner submits NV2A work. The software renderer and display
// may access the same surface after xbox_raster_sync returns.
typedef struct {
    float pos[4];
    float color[4];
    float uvq[3];
} XboxRasterVertex;

typedef struct {
    uint32_t *pixels;
    unsigned width, height, u, v;
    int linear;
} XboxRasterTexture;

int xbox_raster_draw(uint8_t *dst, unsigned width, unsigned height, unsigned pitch,
                     const XboxRasterVertex *vertices, unsigned count, int blend,
                     const XboxRasterTexture *texture);
void xbox_raster_sync(void);
