#ifndef VM_AUDIO_CALLS_H
#define VM_AUDIO_CALLS_H
#include <stdint.h>
/* Experimental fixed-format output. 48 kHz, stereo, signed LE 16-bit. */
enum {VM_SYS_AUDIO_STATUS=120,VM_SYS_AUDIO_WRITE=121,VM_SYS_DESKTOP_AUTO=122};
#define VM_AUDIO_FRAMES 480u
#define VM_AUDIO_BYTES (VM_AUDIO_FRAMES*4u)
#endif
