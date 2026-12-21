#ifndef VIBE_WINDOW_H
#define VIBE_WINDOW_H

#include "abi/vm_calls.h"

#include <stdint.h>

#define VIBE_WINDOW_VERSION 1u
#define VIBE_WINDOW_WIDTH 128u
#define VIBE_WINDOW_HEIGHT 64u
#define VIBE_WINDOW_CLIENT_VA (VM_ANON_BASE + 32u * VM_ANON_PAGE_BYTES)
#define VIBE_WINDOW_READY UINT64_C(1)

/* The server writes the header before resuming the client. A release
 * store to submitted publishes the pixels before the client's IPC notice. */
struct vibe_window_surface {
    uint64_t notice;
    uint32_t version, slot, submitted, closing;
    uint8_t reserved[VM_ANON_PAGE_BYTES - 24];
    uint32_t pixels[VIBE_WINDOW_WIDTH * VIBE_WINDOW_HEIGHT];
};

_Static_assert(sizeof(struct vibe_window_surface) == 9 * VM_ANON_PAGE_BYTES,
               "shared window surface size");

#endif
