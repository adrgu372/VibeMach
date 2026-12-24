#ifndef VIBEMACH_PI_V3D_H
#define VIBEMACH_PI_V3D_H

#include <stddef.h>
#include <stdint.h>

struct v3d_platform {
    volatile uint32_t *registers;
    void *context;
    /* Return zero for unaddressable or unsafe DMA ranges. The provider owns
     * the BCM bus alias and guarantees each supplied range is contiguous. */
    uint32_t (*dma_address)(void *context, const void *address, size_t length);
    void (*dma_clean)(void *context, const void *address, size_t length);
    void (*dma_invalidate)(void *context, const void *address, size_t length);
    uint32_t (*time_us)(void *context);
    int (*enable_qpu)(void *context);
    void (*log)(const char *format, ...);
};

/* Kernel-only API. Probe owns the device from its first hardware access.
 * The platform mappings and context must live as long as the driver. */
int v3d_probe(const struct v3d_platform *platform);
int v3d_available(void);
/* Nonblocking fixed 64x64 offscreen clear. Begin returns 0 on submit;
 * poll returns 0 pending, 1 verified output, negative on failure. */
int v3d_clear_begin(uint32_t color);
int v3d_clear_poll(uint32_t *out,unsigned count);
int v3d_triangle(int x0, int y0, int x1, int y1, int x2, int y2,
                 uint32_t color, uint32_t background, uint32_t *out, unsigned count);
/* Each triangle is six bounded coordinates followed by a packed color. */
int v3d_batch(unsigned side, const uint32_t *triangles, unsigned count,
             uint32_t background, uint32_t *out, unsigned out_count);
/* Hardware scale/compose: render a linear XRGB8888 source into a linear
 * RGBA8888 destination through QPU TMU direct lookups. Destination pitch must
 * equal width * 4 and both buffers must lie in the platform DMA ranges. */
int v3d_blit(void *dst, unsigned dst_w, unsigned dst_h, unsigned dst_pitch,
             const void *src, unsigned src_w, unsigned src_h, unsigned src_stride,
             uint32_t background);
int v3d_blit_available(void);

#endif
