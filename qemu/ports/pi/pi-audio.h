#ifndef VM_PI_AUDIO_H
#define VM_PI_AUDIO_H
#include <stdint.h>
int pi_audio_init(uint32_t dma_mask);
int pi_audio_status(void);
int pi_audio_submit(const int16_t *pcm);
void pi_audio_cancel(void);
void pi_audio_service(void);
void pi_audio_shutdown(void);
#endif
