#ifndef VIBEMACH_VIBEKIT_H
#define VIBEMACH_VIBEKIT_H

#include <stdint.h>
#include "fdt.h"

#define VK_DEVICES 40u
#define VK_DRIVERS 8u

enum vk_class {
    VK_PLATFORM, VK_SERIAL, VK_BLOCK, VK_NETWORK, VK_GRAPHICS, VK_USB,
    VK_INPUT, VK_FRAMEBUFFER, VK_ENTROPY, VK_CLOCK, VK_AUDIO
};

struct vk_device;

struct vk_driver {
    const char *compatible;
    enum vk_class kind;
    int (*probe)(const struct vk_device *device);
    int (*attach)(struct vk_device *device);
    int (*detach)(struct vk_device *device);
    void (*shutdown)(struct vk_device *device);
};

struct vk_device {
    const char *name, *compatible;
    uint64_t mmio, size;
    unsigned irq, irq_edge;
    const struct vk_driver *driver;
    unsigned refs;
};

struct vk_registry {
    struct vk_device devices[VK_DEVICES];
    const struct vk_driver *drivers[VK_DRIVERS];
    unsigned device_count, driver_count;
};

static inline int vk_add_device(struct vk_registry *registry, struct vk_device device) {
    if (!device.compatible || !device.size || device.size > UINT64_MAX - device.mmio ||
        device.irq < 32 || device.irq >= 1020) return -22;
    if (registry->device_count == VK_DEVICES) return -28;
    for (unsigned i = 0; i < registry->device_count; i++) {
        const struct vk_device *other = &registry->devices[i];
        if (other->irq == device.irq ||
            (other->mmio < device.mmio + device.size && device.mmio < other->mmio + other->size))
            return -16;
    }
    device.driver = 0;
    device.refs = 1;
    registry->devices[registry->device_count++] = device;
    return 0;
}

static inline int vk_add_driver(struct vk_registry *registry, const struct vk_driver *driver) {
    if (!driver || !driver->compatible || !driver->probe || !driver->attach) return -22;
    if (registry->driver_count == VK_DRIVERS) return -28;
    for (unsigned i = 0; i < registry->driver_count; i++)
        if (registry->drivers[i] == driver) return -17;
    registry->drivers[registry->driver_count++] = driver;
    return 0;
}

/* Registry operations are serialized by the caller. A bound object stays
 * registered while held by a client, and a driver owns the resource tuple. */
static inline int vk_attach(struct vk_registry *registry, struct vk_device *device) {
    if (device->driver) return -16;
    for (unsigned i = 0; i < registry->driver_count; i++) {
        const struct vk_driver *driver = registry->drivers[i];
        if (!fdt_eq(device->compatible, driver->compatible)) continue;
        int result = driver->probe(device);
        if (result == -19) continue;
        if (result) return result;
        result = driver->attach(device);
        if (!result) device->driver = driver;
        return result;
    }
    return -19;
}

static inline struct vk_device *vk_acquire(struct vk_registry *registry, enum vk_class kind) {
    for (unsigned i = 0; i < registry->device_count; i++) {
        struct vk_device *device = &registry->devices[i];
        if (device->driver && device->driver->kind == kind && device->refs < UINT32_MAX) {
            device->refs++;
            return device;
        }
    }
    return 0;
}

static inline int vk_release(struct vk_device *device) {
    if (!device || device->refs <= 1) return -22;
    device->refs--;
    return 0;
}

static inline int vk_detach(struct vk_device *device) {
    if (!device || !device->driver) return -19;
    if (device->refs != 1) return -16;
    if (!device->driver->detach) return -95;
    int result = device->driver->detach(device);
    if (!result) device->driver = 0;
    return result;
}

static inline void vk_shutdown(struct vk_registry *registry) {
    for (unsigned i = registry->device_count; i-- > 0;) {
        struct vk_device *device = &registry->devices[i];
        if (device->driver && device->driver->shutdown) device->driver->shutdown(device);
    }
}

#endif
