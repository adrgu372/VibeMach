#ifndef VIBEMACH_PI_PLATFORM_H
#define VIBEMACH_PI_PLATFORM_H

#include "qemu-platform.h"

#define PI_RAM_LIMIT UINT64_C(0x3f000000)
#define PI_UART_BASE UINT64_C(0x3f201000)
#define PI_GPIO_FSEL1 UINT64_C(0x3f200004)
#define PI_LOCAL_BASE UINT64_C(0x40000000)
#define PI_SPIN_TABLE UINT64_C(0xd8)
#define PI_TIMER_NS_IRQ (1u << 1)
#define PI_MAILBOX_ZERO_IRQ (1u << 4)
#define PI_WAKE_BIT 1u

static inline volatile uint32_t *pi_local_reg(uintptr_t offset) {
    return (volatile uint32_t *)(PI_LOCAL_BASE + offset);
}

static inline int pi_register_node(struct vm_board *board, const struct qemu_node *node,
                                  unsigned address_cells, unsigned size_cells) {
    if (!node->memory || node->disabled) return 0;
    uint64_t address, size;
    if (board->ram_size || fdt_register(&node->reg, address_cells, size_cells, &address, &size) ||
        node->reg.length != (address_cells + size_cells) * 4 || address || size > PI_RAM_LIMIT)
        return -22;
    board->ram_base = address;
    board->ram_size = size;
    return 0;
}

static inline int pi_boot_option(const struct fdt_view *view, const char *option) {
    size_t option_length = fdt_strlen((const unsigned char *)option, 64);
    if (!option_length || option_length == 64) return 0;
    struct fdt_cursor cursor = {.view = view};
    struct fdt_event event;
    int chosen = 0;
    while (fdt_next(&cursor, &event) > 0) {
        if (event.depth != 1) continue;
        if (event.type == FDT_NODE) chosen = fdt_eq(event.name, "chosen");
        if (!chosen || event.type != FDT_PROPERTY || !fdt_eq(event.name, "bootargs")) continue;
        size_t length = fdt_strlen(event.data, event.length);
        for (size_t i = 0; i + option_length <= length; i++) {
            if (i && event.data[i - 1] != ' ') continue;
            size_t end = i + option_length;
            if (end < length && event.data[end] != ' ') continue;
            size_t j = 0;
            while (j < option_length && event.data[i + j] == (unsigned char)option[j]) j++;
            if (j == option_length) return 1;
        }
    }
    return 0;
}

static inline void pi_console_pins(void) {
    volatile uint32_t *fsel = (volatile uint32_t *)PI_GPIO_FSEL1;
    uint32_t mask = (7u << 12) | (7u << 15);
    *fsel = (*fsel & ~mask) | (4u << 12) | (4u << 15);
}

static inline void pi_release_cpu(unsigned cpu, uintptr_t entry) {
    volatile uint64_t *slot = (volatile uint64_t *)(PI_SPIN_TABLE + cpu * 8);
    *slot = entry;
    /* Firmware reads the spin table with caches disabled. */
    asm volatile("dc cvac, %0; dsb sy; sev" :: "r"(slot) : "memory");
}

static inline void pi_local_init(unsigned cpu) {
    *pi_local_reg(0xc0 + 16 * cpu) = UINT32_MAX;
    *pi_local_reg(0x40 + 4 * cpu) = PI_TIMER_NS_IRQ;
    *pi_local_reg(0x50 + 4 * cpu) = PI_WAKE_BIT;
    asm volatile("dsb sy; isb" ::: "memory");
}

static inline void pi_send_ipi(unsigned mask) {
    asm volatile("dsb ishst" ::: "memory");
    for (unsigned cpu = 0; cpu < VM_CPUS; cpu++)
        if (mask & (1u << cpu)) *pi_local_reg(0x80 + 16 * cpu) = PI_WAKE_BIT;
    asm volatile("dsb sy" ::: "memory");
}

static inline unsigned pi_local_pending(unsigned cpu) {
    return *pi_local_reg(0x60 + 4 * cpu);
}

static inline void pi_ack_ipi(unsigned cpu) {
    *pi_local_reg(0xc0 + 16 * cpu) = PI_WAKE_BIT;
    asm volatile("dsb sy" ::: "memory");
}

#endif
