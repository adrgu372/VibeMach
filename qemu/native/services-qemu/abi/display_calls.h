#ifndef VIBE_DISPLAY_CALLS_H
#define VIBE_DISPLAY_CALLS_H
#include <stdint.h>
enum {VM_SYS_GPU_COLOR=222, VM_SYS_DISPLAY_CONFIGURE=224};
enum vm_display_call { VM_SYS_DISPLAY_OPEN=107, VM_SYS_DISPLAY_BLIT=108, VM_SYS_DISPLAY_PRESENT=109, VM_SYS_DISPLAY_CLOSE=110, VM_SYS_INPUT_READ=111, VM_SYS_INPUT_INFO=112 };
enum vm_clipboard_call { VM_SYS_CLIPBOARD_SET = 118, VM_SYS_CLIPBOARD_GET = 119 };
#define VM_CLIPBOARD_MAX 4096u
#define VM_PIX_XRGB8888 1u
struct vm_display_info {uint32_t width,height,stride,format;};
struct vm_display_blit {uint32_t x,y,width,height,stride,reserved;uint64_t pixels;};
struct vm_input_event {uint16_t type,code;int32_t value;};
struct vm_input_info {uint32_t devices,dropped;};
/* Raw Linux input event codes, same wire values as VirtIO Input. */
enum vm_input_type {VM_EV_SYN=0,VM_EV_KEY=1,VM_EV_REL=2,VM_EV_ABS=3};
#endif
