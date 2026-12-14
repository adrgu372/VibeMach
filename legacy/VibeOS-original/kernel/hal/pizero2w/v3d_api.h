#ifndef VIBE_V3D_API_H
#define VIBE_V3D_API_H
#include <stdint.h>
/* All coordinates 0..127, colors packed in native GPU order. Output 128x128
 * tightly packed 32-bit pixels. Only a fixed shader; no raw GPU addresses. */
int vibe_v3d_available(void);
int vibe_v3d_triangle(int x0,int y0,int x1,int y1,int x2,int y2,
                      uint32_t color,uint32_t background,uint32_t *out,unsigned count);
/* Each triangle: x0,y0,x1,y1,x2,y2, packed color. No GPU addresses.
 * side=128 or 256; count=1..32; out_count must equal side*side. */
int vibe_v3d_batch(unsigned side,const uint32_t *triangles,unsigned count,
                   uint32_t background,uint32_t *out,unsigned out_count);
void vibe_v3d_boot_probe(void);
#endif
