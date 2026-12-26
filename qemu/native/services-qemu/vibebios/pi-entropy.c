/* SPDX-License-Identifier: GPL-3.0-only */
#include "pi-drivers.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
/* BCM2835/2837 hardware RNG. No timestamp/pseudo-random fallback.
 * Access serialized by the native syscall scheduler lock. */
#define PI_RNG_BASE 0x3f104000UL
#define PI_RNG_CTRL 0x00
#define PI_RNG_STATUS 0x04
#define PI_RNG_DATA 0x08
#define PI_RNG_ENABLE 1u
#define PI_RNG_WARMUP 0x40000u
static uint32_t pi_rng_last;
static unsigned pi_rng_have,pi_rng_failed;
static void pi_rng_init(void) {
    REG(PI_RNG_BASE+PI_RNG_STATUS)=PI_RNG_WARMUP;
    REG(PI_RNG_BASE+PI_RNG_CTRL)=PI_RNG_ENABLE;
    asm volatile("dsb sy" ::: "memory");
}
static int pi_rng_read(unsigned char *out,unsigned count) {
    if(!count)return 0;
    if(pi_rng_failed)return -5;
    /* The FIFO can hold fewer words than the caller requested. */
    unsigned words=REG(PI_RNG_BASE+PI_RNG_STATUS)>>24;
    unsigned done=0;
    for(unsigned i=0;i<words&&done<count;i++) {
        uint32_t word=REG(PI_RNG_BASE+PI_RNG_DATA);
        if(pi_rng_have && word==pi_rng_last){pi_rng_failed=1;return -5;}
        pi_rng_last=word;pi_rng_have=1;
        for(unsigned j=0;j<4 && done<count;j++,done++)out[done]=(unsigned char)(word>>(8*j));
    }
    return done?(int)done:-11;
}

const struct vb_pi_entropy_ops vb_pi_entropy={
    .h=VB_PI_HEADER(VB_PI_ENTROPY,vb_pi_entropy_ops),
    .init=pi_rng_init,
    .read=pi_rng_read,
};
