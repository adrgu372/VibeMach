#ifndef VIBEMACH_PI_DISPLAY_H
#define VIBEMACH_PI_DISPLAY_H

#include "abi/display_calls.h"

#define PI_DISPLAY_MAX_WIDTH 1920u
#define PI_DISPLAY_MAX_HEIGHT 1080u

uint32_t pi_display_dma_channels(void);
int pi_board_mac(uint8_t mac[6]);
int pi_display_open(uint64_t arm_ram_end, int full_hd);
void pi_display_console_char(unsigned char ch);
int pi_display_console_cursor_keys(void);
void pi_display_console_service(int visible);
int pi_display_info(struct vm_display_info *info);
int pi_display_set_mode(unsigned width, unsigned height);
int pi_display_set_fps(unsigned fps);
int pi_display_configure(unsigned width, unsigned height, unsigned fps);
void pi_display_damage(unsigned x,unsigned y,unsigned w,unsigned h);
void pi_display_gpu_service(void);
int pi_display_gpu_color(uint32_t *color);
int pi_display_present(const uint32_t *source);
int pi_display_probe_v3d(uintptr_t kernel_start, uintptr_t kernel_end);

#endif
