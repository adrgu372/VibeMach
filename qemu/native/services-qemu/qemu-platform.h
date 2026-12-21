#ifndef VIBEMACH_QEMU_PLATFORM_H
#define VIBEMACH_QEMU_PLATFORM_H

#include "vibekit.h"
#include "physmem.h"

#define QEMU_RAM_BASE UINT64_C(0x40000000)
#define QEMU_RAM_LIMIT UINT64_C(0x80000000)
#define QEMU_DTB_LIMIT (2u * 1024u * 1024u)
#define QEMU_UART_BASE UINT64_C(0x09000000)
#define QEMU_RTC_BASE UINT64_C(0x09010000)
#define QEMU_VIO_BASE UINT64_C(0x0a000000)
#define QEMU_VIO_END UINT64_C(0x0a004000)

struct vm_board {
    uint64_t ram_base, ram_size;
    struct vk_registry registry;
    struct pm_map fixed;
};

struct qemu_node {
    const char *name;
    struct fdt_event reg, interrupts;
    unsigned serial, rtc, virtio, memory, disabled;
};

static inline int qemu_register_node(struct vm_board *platform,
                                      const struct qemu_node *node, unsigned ac, unsigned sc) {
    if (node->disabled || !(node->serial || node->rtc || node->virtio || node->memory)) return 0;
    if (node->serial + node->rtc + node->virtio + node->memory != 1) return -22;
    uint64_t address, size;
    if (fdt_register(&node->reg, ac, sc, &address, &size)) return -22;
    if (node->memory) {
        if (platform->ram_size || address != QEMU_RAM_BASE || size > QEMU_RAM_LIMIT - address)
            return -22;
        platform->ram_base = address;
        platform->ram_size = size;
        return 0;
    }
    if (node->serial && (address != QEMU_UART_BASE || size != 0x1000)) return -22;
    if (node->rtc && (address != QEMU_RTC_BASE || size != 0x1000)) return -22;
    if (node->virtio && (address < QEMU_VIO_BASE || address >= QEMU_VIO_END ||
                         address % 0x200 || size != 0x200)) return -22;
    if (node->interrupts.length != 12 || fdt_word(node->interrupts.data) != 0) return -22;
    unsigned spi = fdt_word(node->interrupts.data + 4);
    unsigned flags = fdt_word(node->interrupts.data + 8);
    if (spi >= 988 || (flags != 1 && flags != 4)) return -22;
    if ((node->serial && (spi != 1 || flags != 4)) || (node->rtc && (spi != 2 || flags != 4)) ||
        (node->virtio && spi != 16 + (address - QEMU_VIO_BASE) / 0x200)) return -22;
    return vk_add_device(&platform->registry, (struct vk_device){
        .name = node->name, .compatible = node->serial ? "arm,pl011" : node->rtc ? "arm,pl031" : "virtio,mmio",
        .mmio = address, .size = size, .irq = spi + 32, .irq_edge = flags == 1
    });
}

static inline int qemu_reserve_cells(struct pm_map *map, const struct fdt_event *reg,
                                     unsigned ac, unsigned sc) {
    if (!reg->data || !reg->length || !ac || ac > 2 || !sc || sc > 2) return -22;
    size_t stride = (ac + sc) * 4;
    struct fdt_event tuple = *reg;
    while (tuple.length) {
        uint64_t base, size;
        if (fdt_register(&tuple, ac, sc, &base, &size)) return -22;
        int result = pm_add_range(map, base, size);
        if (result) return result;
        tuple.data += stride;
        tuple.length -= stride;
    }
    return 0;
}

static inline int vm_read_tree(struct vm_board *platform, const struct fdt_view *view,
                              int (*register_node)(struct vm_board *, const struct qemu_node *,
                                                   unsigned, unsigned)) {
    unsigned ac = 2, sc = 1;
    unsigned reserved_node = 0, reserved_ac = 0, reserved_sc = 0;
    unsigned reserved_disabled = 0;
    struct fdt_event child_reg = {0}, child_size = {0};
    for (size_t i = 0; i < view->reservation_count; i++) {
        const unsigned char *entry = view->reservations + i * 16;
        int result = pm_add_range(&platform->fixed, fdt_pair(entry), fdt_pair(entry + 8));
        if (result) return result;
    }
    struct fdt_cursor cursor = { .view = view };
    struct fdt_event event;
    struct qemu_node node = {0};
    int result;
    while ((result = fdt_next(&cursor, &event)) > 0) {
        if (reserved_node && event.depth == 1 && event.type == FDT_PROPERTY) {
            if (fdt_eq(event.name, "ranges") && event.length) return -22;
            if (fdt_eq(event.name, "#address-cells") || fdt_eq(event.name, "#size-cells")) {
                if (event.length != 4) return -22;
                unsigned cells = fdt_word(event.data);
                if (!cells || cells > 2) return -22;
                if (event.name[1] == 'a') reserved_ac = cells;
                else reserved_sc = cells;
            }
        } else if (reserved_node && event.depth == 2) {
            if (event.type == FDT_NODE) {
                child_reg = (struct fdt_event){0};
                child_size = (struct fdt_event){0};
                reserved_disabled = 0;
            } else if (event.type == FDT_PROPERTY && fdt_eq(event.name, "reg")) {
                child_reg = event;
            } else if (event.type == FDT_PROPERTY && fdt_eq(event.name, "size")) {
                child_size = event;
            } else if (event.type == FDT_PROPERTY && fdt_eq(event.name, "status")) {
                int ok = fdt_string_has(&event, "okay");
                int short_ok = fdt_string_has(&event, "ok");
                if (ok < 0 || short_ok < 0) return -22;
                reserved_disabled = !ok && !short_ok;
            } else if (event.type == FDT_END_NODE && !reserved_disabled) {
                /* Dynamic reservations have no assigned physical address. */
                if (!child_reg.data && child_size.data && reserved_sc &&
                    child_size.length == reserved_sc * 4 &&
                    (reserved_sc == 1 ? fdt_word(child_size.data) : fdt_pair(child_size.data)))
                    continue;
                int reserved = qemu_reserve_cells(&platform->fixed, &child_reg, reserved_ac, reserved_sc);
                if (reserved) return reserved;
            }
        } else if (event.depth == 0 && event.type == FDT_PROPERTY) {
            if (fdt_eq(event.name, "#address-cells") || fdt_eq(event.name, "#size-cells")) {
                if (event.length != 4) return -22;
                unsigned cells = fdt_word(event.data);
                if (!cells || cells > 2) return -22;
                if (event.name[1] == 'a') ac = cells;
                else sc = cells;
            }
        } else if (event.depth == 1 && event.type == FDT_NODE) {
            node = (struct qemu_node){ .name = event.name };
            reserved_node = fdt_eq(event.name, "reserved-memory");
            reserved_ac = ac;
            reserved_sc = sc;
        } else if (event.depth == 1 && event.type == FDT_PROPERTY) {
            if (fdt_eq(event.name, "reg")) node.reg = event;
            else if (fdt_eq(event.name, "interrupts")) node.interrupts = event;
            else if (fdt_eq(event.name, "compatible")) {
                int serial = fdt_string_has(&event, "arm,pl011");
                int rtc = fdt_string_has(&event, "arm,pl031");
                int virtio = fdt_string_has(&event, "virtio,mmio");
                if (serial < 0 || rtc < 0 || virtio < 0) return -22;
                node.serial = (unsigned)serial;
                node.rtc = (unsigned)rtc;
                node.virtio = (unsigned)virtio;
            } else if (fdt_eq(event.name, "device_type")) {
                int memory = fdt_string_has(&event, "memory");
                if (memory < 0) return -22;
                node.memory = (unsigned)memory;
            } else if (fdt_eq(event.name, "status")) {
                int ok = fdt_string_has(&event, "okay");
                int short_ok = fdt_string_has(&event, "ok");
                if (ok < 0 || short_ok < 0) return -22;
                node.disabled = !ok && !short_ok;
            }
        } else if (event.depth == 1 && event.type == FDT_END_NODE) {
            if (reserved_node) {
                reserved_node = 0;
                continue;
            }
            int registered = register_node(platform, &node, ac, sc);
            if (registered) return registered;
        }
    }
    if (result < 0) return result;
    return platform->ram_size ? 0 : -19;
}

static inline int qemu_read_tree(struct vm_board *platform, const struct fdt_view *view) {
    int result = vm_read_tree(platform, view, qemu_register_node);
    if (result) return result;
    return platform->registry.device_count ? 0 : -19;
}

#endif
