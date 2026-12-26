/* SPDX-License-Identifier: GPL-3.0-only */
#include "pi-drivers.h"
#include "pi-display.h"
_Static_assert(VB_PI_DISPLAY_MAX_WIDTH==PI_DISPLAY_MAX_WIDTH && VB_PI_DISPLAY_MAX_HEIGHT==PI_DISPLAY_MAX_HEIGHT,"framebuffer ABI");
const struct vb_pi_display_ops vb_pi_display={
    .h=VB_PI_HEADER(VB_PI_DISPLAY,vb_pi_display_ops),
    .open=pi_display_open,
    .info=pi_display_info,
    .configure=pi_display_configure,
    .damage=pi_display_damage,
    .present=pi_display_present,
    .console_char=pi_display_console_char,
    .console_service=pi_display_console_service,
    .gpu_color=pi_display_gpu_color,
    .gpu_service=pi_display_gpu_service,
    .probe_v3d=pi_display_probe_v3d,
    .dma_channels=pi_display_dma_channels,
    .board_mac=pi_board_mac,
    .console_cursor_keys=pi_display_console_cursor_keys,
};
