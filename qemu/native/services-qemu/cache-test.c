#include "block.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define SECTORS (BC_SLOTS * 2u)

struct test_disk {
    unsigned char data[SECTORS][BLOCK_SECTOR_SIZE];
    unsigned writes, flushes;
    int fail_write, fail_flush;
};

static int read_sector(void *context, uint64_t lba, unsigned char *data) {
    struct test_disk *disk = context;
    assert(lba < SECTORS);
    memcpy(data, disk->data[lba], BLOCK_SECTOR_SIZE);
    return 0;
}

static int write_sector(void *context, uint64_t lba, const unsigned char *data) {
    struct test_disk *disk = context;
    assert(lba < SECTORS);
    disk->writes++;
    if (disk->fail_write) return -5;
    memcpy(disk->data[lba], data, BLOCK_SECTOR_SIZE);
    return 0;
}

static int flush(void *context) {
    struct test_disk *disk = context;
    disk->flushes++;
    return disk->fail_flush ? -5 : 0;
}

static void init(struct blockcache *cache, struct test_disk *disk) {
    *cache = (struct blockcache){
        .dev = { .sectors = SECTORS, .read_sector = read_sector, .ctx = disk,
                 .write_sector = write_sector, .flush = flush }
    };
    memset(disk, 0, sizeof(*disk));
}

int main(void) {
    struct blockcache cache;
    struct test_disk disk;
    unsigned char data[BLOCK_SECTOR_SIZE];
    memset(data, 0x31, sizeof(data));
    init(&cache, &disk);

    struct bc_line *pins[BC_SLOTS], *line;
    for (unsigned i = 0; i < BC_SLOTS; i++) assert(!bc_pin(&cache, i, &pins[i]));
    assert(bc_pin(&cache, BC_SLOTS, &line) == -11);
    assert(bc_stage_sector(&cache, 3, data) == -16);
    for (unsigned i = 0; i < BC_SLOTS; i++) bc_unpin(pins[i]);

    for (unsigned i = 0; i < BC_SLOTS; i++) assert(!bc_stage_sector(&cache, i, data));
    unsigned char value = 0;
    assert(!bc_read(&cache, 3 * BLOCK_SECTOR_SIZE, &value, 1));
    assert(value == 0x31 && !disk.writes && !disk.flushes);
    assert(!bc_pin(&cache, 1, &line));
    assert(bc_flush(&cache) == -16 && bc_write_sector(&cache, 1, data) == -16);
    assert(!disk.writes && !disk.flushes);
    bc_unpin(line);
    assert(!bc_pin(&cache, BC_SLOTS, &line)); /* Eviction drains all dirty lines. */
    bc_unpin(line);
    assert(disk.writes == BC_SLOTS && disk.flushes == 1);
    for (unsigned i = 0; i < BC_SLOTS; i++)
        assert(!memcmp(disk.data[i], data, BLOCK_SECTOR_SIZE));

    assert(!bc_stage_sector(&cache, BC_SLOTS, data));
    disk.fail_write = 1;
    assert(bc_flush(&cache) == -5 && cache.write_failed);
    assert(!bc_lookup(&cache, BC_SLOTS) && disk.flushes == 1);
    assert(bc_stage_sector(&cache, BC_SLOTS + 1, data) == -5);
    assert(!bc_read(&cache, BC_SLOTS * BLOCK_SECTOR_SIZE, &value, 1) && value == 0);

    init(&cache, &disk);
    assert(!bc_stage_sector(&cache, 1, data));
    disk.fail_flush = 1;
    assert(bc_flush(&cache) == -5 && cache.write_failed);
    assert(disk.writes == 1 && disk.flushes == 1 && !bc_lookup(&cache, 1));
    assert(bc_write_sector(&cache, 2, data) == -5 && disk.writes == 1);
    puts("[HOST] PASS cache pinning, dirty readback, eviction, flush and error fencing");
    return 0;
}
