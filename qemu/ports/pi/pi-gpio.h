#ifndef VIBEMACH_PI_GPIO_H
#define VIBEMACH_PI_GPIO_H

#include "vm-pi-driver.h"

#define PI_GPIO ((volatile uint32_t *)UINT64_C(0x3f200000))
enum { GPIO_OUTPUT = 1, GPIO_ALT3 = 7, GPIO_PULL_NONE = 0, GPIO_PULL_UP = 2 };

static inline void gpio_set_function(unsigned pin, unsigned function) {
    unsigned reg = pin / 10;
    unsigned shift = (pin % 10) * 3;
    PI_GPIO[reg] = (PI_GPIO[reg] & ~(7u << shift)) | (function << shift);
    asm volatile("dsb sy" ::: "memory");
}

static inline void gpio_set(unsigned pin, int high) {
    PI_GPIO[(high ? 0x1c : 0x28) / 4 + pin / 32] = 1u << (pin % 32);
    asm volatile("dsb sy" ::: "memory");
}

static inline void gpio_pull_delay(void) {
    unsigned start = hal_get_time_us();
    while (hal_get_time_us() - start < 5) asm volatile("yield");
}

static inline void gpio_set_pull_mask(uint32_t mask, unsigned bank, unsigned pull) {
    PI_GPIO[0x94 / 4] = pull;
    gpio_pull_delay();
    PI_GPIO[0x98 / 4 + bank] = mask;
    gpio_pull_delay();
    PI_GPIO[0x94 / 4] = 0;
    PI_GPIO[0x98 / 4 + bank] = 0;
    asm volatile("dsb sy" ::: "memory");
}

static inline void gpio_set_pull(unsigned pin, unsigned pull) {
    gpio_set_pull_mask(1u << (pin % 32), pin / 32, pull);
}

#endif
