#include "qemu-platform.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_word(unsigned char *p, uint32_t v) {
    for (unsigned i = 0; i < 4; i++) p[i] = (unsigned char)(v >> (24 - i * 8));
}

static int serial_probe(const struct vk_device *device) {
    return device->mmio == QEMU_UART_BASE ? 0 : -19;
}

static int attached, detached, stopped;
static int serial_attach(struct vk_device *device) {
    assert(device->refs == 1 && !device->driver);
    attached++;
    return 0;
}

static int serial_detach(struct vk_device *device) {
    assert(device->refs == 1 && device->driver);
    detached++;
    return 0;
}

static void serial_shutdown(struct vk_device *device) {
    assert(device->refs == 1 && device->driver);
    stopped++;
}

static void registry_checks(struct qemu_platform *platform) {
    const struct vk_driver serial = {
        .compatible = "arm,pl011", .kind = VK_SERIAL, .probe = serial_probe,
        .attach = serial_attach, .detach = serial_detach, .shutdown = serial_shutdown,
    };
    struct vk_registry *registry = &platform->registry;
    assert(!vk_add_driver(registry, &serial));
    assert(vk_add_driver(registry, &serial) == -17);
    for (unsigned i = 0; i < registry->device_count; i++) {
        struct vk_device *device = &registry->devices[i];
        assert(vk_add_device(registry, *device) == -16);
        int result = vk_attach(registry, device);
        assert(result == (fdt_eq(device->compatible, serial.compatible) ? 0 : -19));
    }
    assert(attached == 1);
    struct vk_device *device = vk_acquire(registry, VK_SERIAL);
    assert(device && device->irq == 33 && !device->irq_edge && vk_detach(device) == -16);
    assert(!vk_release(device) && vk_release(device) == -22);
    assert(!vk_detach(device) && detached == 1 && !vk_acquire(registry, VK_SERIAL));
    assert(!vk_attach(registry, device) && attached == 2);
    vk_shutdown(registry);
    assert(stopped == 1);
}

int main(int argc, char **argv) {
    assert(argc == 2);
    FILE *fixture = fopen(argv[1], "rb");
    assert(fixture && !fseek(fixture, 0, SEEK_END));
    long length = ftell(fixture);
    assert(length > 0 && length <= QEMU_DTB_LIMIT);
    rewind(fixture);
    size_t count = (size_t)length;
    unsigned char *data = malloc(count), *edit = malloc(count);
    assert(data && edit && fread(data, 1, count, fixture) == count && !fclose(fixture));

    struct fdt_view valid, view;
    assert(!fdt_open(&valid, data, count));
    assert(fdt_open(&view, data, valid.total_size - 1) == -22);
    struct qemu_platform platform = {0};
    assert(!qemu_read_tree(&platform, &valid));
    assert(platform.ram_base == QEMU_RAM_BASE && platform.ram_size == 128u * 1024u * 1024u);
    assert(platform.registry.device_count == 34);
    registry_checks(&platform);

    memcpy(edit, data, count);
    set_word(edit + 16, fdt_word(edit + 8)); /* Reservation map overlaps structure. */
    assert(fdt_open(&view, edit, count) == -22);
    memcpy(edit, data, count);
    set_word(edit + 24, 18); /* New incompatible binary format. */
    assert(fdt_open(&view, edit, count) == -22);
    memcpy(edit, data, count);
    set_word(edit + fdt_word(edit + 8), FDT_END_NODE); /* No matching root. */
    assert(!fdt_open(&view, edit, count));
    platform = (struct qemu_platform){0};
    assert(qemu_read_tree(&platform, &view) == -22);

    uint32_t state = 0x613bf92a;
    for (unsigned i = 0; i < 3200; i++) {
        memcpy(edit, data, valid.total_size);
        state = state * 1664525u + 1013904223u;
        size_t active = fdt_word(data + 12) + fdt_word(data + 32);
        size_t offset = state % (active - 3);
        set_word(edit + offset, (state << 11) ^ (state >> 7));
        platform = (struct qemu_platform){0};
        if (!fdt_open(&view, edit, count)) {
            int result = qemu_read_tree(&platform, &view);
            assert(result == 0 || result == -22 || result == -16 || result == -19 || result == -28);
        }
    }
    free(edit);
    free(data);
    puts("[HOST] PASS QEMU FDT resource discovery, malformed blobs and VibeKit lifecycle");
    return 0;
}
