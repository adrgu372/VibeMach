#ifndef PI_DIAG_H
#define PI_DIAG_H
#include <stdint.h>
#include <stddef.h>
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
extern int pi_cache_active;
int pi_cache_enable(void);
void pi_uart_init(void);
int pi_getc(void);
void pi_putc(char);
void pi_screen_init(void);
void pi_screen_start(void);
void pi_screen_clean(const void *,size_t);
int pi_screen_set_offset(unsigned);
int pi_screen_get_offset(unsigned *);
const char *pi_screen_mode(void);
unsigned pi_screen_scrolls(void);
unsigned pi_screen_pan_failures(void);
unsigned pi_uart_dropped(void);
void pi_screen_char(char);
void pi_screen_flush(void);
void pi_screen_triangle(const uint32_t *,unsigned);
uint32_t pi_dma_address(void *,const void *,size_t);
void pi_dma_clean(void *,const void *,size_t);
void pi_dma_invalidate(void *,const void *,size_t);
uint32_t pi_gpu_time(void *);
int pi_enable_qpu(void *);
uint32_t pi_revision(void);
void pi_usb_poll(void);
void pi_rng_start(void);
int pi_rng_test(char *,unsigned);
const char *pi_rng_error(void);
#endif
