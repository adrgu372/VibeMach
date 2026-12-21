#ifndef VIBEMACH_PI_DRIVER_H
#define VIBEMACH_PI_DRIVER_H

#include <stddef.h>
#include <stdarg.h>
#include <stdint.h>

void *memcpy(void *, const void *, size_t);
void *memmove(void *, const void *, size_t);
void *memset(void *, int, size_t);
int vm_pi_log(const char *format, ...) __attribute__((format(printf, 1, 2)));
int vm_pi_vlog(const char *format, va_list args);

uint32_t hal_get_time_us(void);
void sleep_ms(uint32_t ms);
void hal_irq_register_handler(int irq, void (*handler)(void));
void hal_irq_enable_irq(int irq);
void hal_usb_service(void);
int hal_usb_init(void);

#define printf vm_pi_log

#endif
