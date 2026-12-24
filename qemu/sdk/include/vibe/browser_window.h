/* SPDX-License-Identifier: GPL-3.0-only
 * Shared window surface between VibeDesktop and VibeWeb (isolated EL0 child).
 * The desktop maps one page-aligned anonymous region and shares it with a
 * suspended child at VIBE_BROWSER_VA before resuming it. */
#ifndef VIBE_BROWSER_WINDOW_H
#define VIBE_BROWSER_WINDOW_H
#include <stdint.h>
#define VIBE_BROWSER_VERSION 2u
#define VIBE_BROWSER_W 1920u
#define VIBE_BROWSER_H 1080u
#define VIBE_BROWSER_VA 0x82000000ULL
#define VIBE_BROWSER_EVENTS 64
#define VIBE_BROWSER_HEADER_BYTES 4096u
#define VIBE_BROWSER_BYTES (VIBE_BROWSER_HEADER_BYTES + VIBE_BROWSER_W * VIBE_BROWSER_H * 4u)
enum vibe_browser_state { VBS_START = 0, VBS_READY = 1, VBS_CLOSED = 2 };
struct vibe_browser_event { uint16_t type, code; int32_t value; };
struct vibe_browser_surface {
    uint32_t version, width, height, stride;
    uint32_t seq, state, closing, busy;
    uint32_t input_head, input_tail;
    uint32_t want_width, want_height;
    struct vibe_browser_event events[VIBE_BROWSER_EVENTS];
    uint8_t padding[VIBE_BROWSER_HEADER_BYTES - 12 * 4 - VIBE_BROWSER_EVENTS * 8];
    uint32_t pixels[VIBE_BROWSER_W * VIBE_BROWSER_H];
};
#endif
