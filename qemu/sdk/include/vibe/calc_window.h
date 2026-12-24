/* SPDX-License-Identifier: GPL-3.0-only
 * Versioned two-buffer surface shared by the desktop and an EL0 client.
 * Parent writes command only after seeing the previous READY sequence.
 * Child writes the other buffer, then release-publishes READY. */
#ifndef VIBE_CALC_WINDOW_H
#define VIBE_CALC_WINDOW_H
#include "abi/vm_calls.h"
#include <stdint.h>
#define VIBE_CALC_VERSION 2u
#define VIBE_CALC_W 192u
#define VIBE_CALC_H 128u
#define VIBE_CALC_VA VM_ANON_BASE
#define VIBE_CALC_KEYS "789/456*123-C0=+"
enum vibe_calc_state {VC_START,VC_READY,VC_REQUEST};
struct vibe_calc_surface {
 uint32_t version,state,closing,seq,front,command;
 int64_t value,left;
 uint32_t op,fresh,error,pad;
 uint8_t reserved[4096-56];
 uint32_t pixels[2][VIBE_CALC_W*VIBE_CALC_H];
};
_Static_assert(sizeof(struct vibe_calc_surface)==49*4096u,"calc pages");
#endif
