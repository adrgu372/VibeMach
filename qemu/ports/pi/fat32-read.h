#ifndef VIBEMACH_FAT32_READ_H
#define VIBEMACH_FAT32_READ_H

#include <string.h>

#include "block.h"
#include "vfs.h"

enum { FAT32_END = 0x0ffffff8, FAT32_FIRST_RESERVED = 0x0ffffff0 };

struct fat32_volume {
    struct blockcache cache;
    uint64_t fat_lba, data_lba;
    uint32_t root, cluster_count, sectors_per_cluster;
    uint32_t node_cluster[VF_NODES];
};

struct fat32_chain {
    uint32_t current, checkpoint, hops;
};

static int fat32_layout(struct fat32_volume *volume, const unsigned char *bpb,
                        uint64_t start, uint64_t available) {
    uint32_t sectors = le32(bpb + 32), fat_sectors = le32(bpb + 36);
    uint32_t reserved = le16(bpb + 14), copies = bpb[16], cluster = bpb[13];
    uint32_t flags = le16(bpb + 40), root = le32(bpb + 44);
    if (bpb[510] != 0x55 || bpb[511] != 0xaa || le16(bpb + 11) != BLOCK_SECTOR_SIZE ||
        !cluster || cluster > 128 || (cluster & (cluster - 1)) || !reserved ||
        !copies || copies > 2 || !fat_sectors || le16(bpb + 17) || le16(bpb + 19) ||
        le16(bpb + 22) || le16(bpb + 42) || sectors > available)
        return -22;
    uint64_t metadata = reserved + (uint64_t)copies * fat_sectors;
    if (metadata >= sectors) return -22;
    uint32_t count = (uint32_t)(sectors - metadata) / cluster;
    unsigned active = flags & 0x80 ? flags & 15 : 0;
    if (active >= copies || count < 65525 || count + 1 >= FAT32_FIRST_RESERVED ||
        (uint64_t)fat_sectors * (BLOCK_SECTOR_SIZE / 4) < count + 2 ||
        root < 2 || root >= count + 2)
        return -22;
    volume->fat_lba = start + reserved + (uint64_t)active * fat_sectors;
    volume->data_lba = start + metadata;
    volume->root = root;
    volume->cluster_count = count;
    volume->sectors_per_cluster = cluster;
    return 0;
}

static int fat32_open(struct fat32_volume *volume) {
    unsigned char sector[BLOCK_SECTOR_SIZE];
    int result = bc_read(&volume->cache, 0, sector, sizeof(sector));
    if (result) return result;
    if (!fat32_layout(volume, sector, 0, volume->cache.dev.sectors)) return 0;
    if (le16(sector + 510) != 0xaa55) return -22;
    for (unsigned index = 0; index < 4; index++) {
        const unsigned char *partition = sector + 446 + index * 16;
        if (partition[4] != 0x0b && partition[4] != 0x0c) continue;
        uint64_t start = le32(partition + 8), sectors = le32(partition + 12);
        if (!start || start >= volume->cache.dev.sectors ||
            sectors > volume->cache.dev.sectors - start) return -22;
        unsigned char boot[BLOCK_SECTOR_SIZE];
        result = bc_read(&volume->cache, start * BLOCK_SECTOR_SIZE, boot, sizeof(boot));
        if (result) return result;
        return fat32_layout(volume, boot, start, sectors);
    }
    return -19;
}

static int fat32_cluster_ok(const struct fat32_volume *volume, uint32_t cluster) {
    return cluster >= 2 && cluster < volume->cluster_count + 2;
}

static int fat32_next(struct fat32_volume *volume, uint32_t cluster, uint32_t *next) {
    if (!fat32_cluster_ok(volume, cluster)) return -5;
    unsigned char entry[4];
    if (bc_read(&volume->cache, volume->fat_lba * BLOCK_SECTOR_SIZE + cluster * UINT64_C(4),
                entry, sizeof(entry))) return -5;
    *next = le32(entry) & UINT32_C(0x0fffffff);
    if (*next >= FAT32_END) return 1;
    return fat32_cluster_ok(volume, *next) ? 0 : -5;
}

static int fat32_advance(struct fat32_volume *volume, struct fat32_chain *chain) {
    uint32_t next;
    int result = fat32_next(volume, chain->current, &next);
    if (result) return result;
    chain->hops++;
    if (chain->hops >= volume->cluster_count) return -5;
    if (chain->hops % 2 == 0 && fat32_next(volume, chain->checkpoint, &chain->checkpoint))
        return -5;
    if (chain->checkpoint == next) return -5;
    chain->current = next;
    return 0;
}

static uint64_t fat32_cluster_byte(const struct fat32_volume *volume, uint32_t cluster) {
    return (volume->data_lba + (uint64_t)(cluster - 2) * volume->sectors_per_cluster) *
           BLOCK_SECTOR_SIZE;
}

static int fat32_read(struct fat32_volume *volume, unsigned node, uint64_t offset,
                      unsigned char *output, unsigned length) {
    uint32_t first = volume->node_cluster[node];
    if (!fat32_cluster_ok(volume, first)) return -5;
    unsigned cluster_bytes = volume->sectors_per_cluster * BLOCK_SECTOR_SIZE;
    struct fat32_chain chain = {first, first, 0};
    for (uint64_t skip = offset / cluster_bytes; skip; skip--)
        if (fat32_advance(volume, &chain)) return -5;
    unsigned in_cluster = (unsigned)(offset % cluster_bytes);
    while (length) {
        unsigned span = cluster_bytes - in_cluster;
        if (span > length) span = length;
        int result = bc_read(&volume->cache, fat32_cluster_byte(volume, chain.current) + in_cluster,
                             output, span);
        if (result) return result;
        length -= span;
        if (!length) break;
        if (fat32_advance(volume, &chain)) return -5;
        output += span;
        in_cluster = 0;
    }
    return 0;
}

/* Preserve the portable short-name alias, even when an LFN is present. */
static int fat32_short_name(const unsigned char *entry, char name[13]) {
    unsigned count = 0;
    for (unsigned field = 0; field < 2; field++) {
        unsigned start = field ? 8 : 0;
        unsigned end = field ? 11 : 8;
        while (end > start && entry[end - 1] == ' ') end--;
        if (field && end > start) name[count++] = '.';
        for (unsigned i = start; i < end; i++) {
            unsigned char code = entry[i];
            if (code >= 'A' && code <= 'Z') code += 'a' - 'A';
            if (!vf_name_char((char)code) || code == '.') return -22;
            name[count++] = (char)code;
        }
        if (!count) return -22;
    }
    name[count] = 0;
    return (int)count;
}

static int fat32_add_children(struct fat32_volume *volume, struct vf_fs *vfs, unsigned dir,
                              unsigned first_node) {
    uint32_t first = volume->node_cluster[dir];
    struct fat32_chain chain = {first, first, 0};
    unsigned char sector[BLOCK_SECTOR_SIZE];
    const char *parent = vfs->node[dir].path;
    unsigned prefix = vf_len(parent);
    /* Boot directories are bounded to keep malformed media from delaying boot. */
    for (unsigned visited = 0; visited < 32; visited++) {
        for (unsigned block = 0; block < volume->sectors_per_cluster; block++) {
            uint64_t offset = fat32_cluster_byte(volume, chain.current) + block * BLOCK_SECTOR_SIZE;
            if (bc_read(&volume->cache, offset, sector, sizeof(sector))) return -5;
            for (unsigned slot = 0; slot < sizeof(sector); slot += 32) {
                const unsigned char *entry = sector + slot;
                if (!entry[0]) return 0;
                if (entry[0] == 0xe5 || entry[0] == '.' || (entry[11] & 8)) continue;
                char path[VF_PATH], name[13];
                int length = fat32_short_name(entry, name);
                if (length < 0 || prefix + 1 + (unsigned)length >= VF_PATH) continue;
                memcpy(path, parent, prefix);
                path[prefix] = '/';
                memcpy(path + prefix + 1, name, (unsigned)length + 1);
                uint32_t start = ((uint32_t)le16(entry + 20) << 16 | le16(entry + 26)) & 0x0fffffff;
                unsigned directory = (entry[11] & 16) != 0;
                uint32_t size = directory ? 0 : le32(entry + 28);
                if ((directory || size || start) && !fat32_cluster_ok(volume, start)) return -5;
                if (directory) {
                    for (unsigned i = first_node; i < vfs->count; i++)
                        if (vfs->node[i].type == VF_DIR && volume->node_cluster[i] == start)
                            return -5;
                }
                int node = vf_add(vfs, path, directory ? VF_DIR : VF_REG, 0, size);
                if (node < 0) return node;
                volume->node_cluster[node] = start;
            }
        }
        int result = fat32_advance(volume, &chain);
        if (result) return result == 1 ? 0 : result;
    }
    return -27;
}

static int fat32_mount(struct fat32_volume *volume, struct vf_fs *vfs) {
    int result = fat32_open(volume);
    if (result) return result;
    unsigned first = vfs->count;
    int root = vf_add(vfs, "/boot", VF_DIR, 0, 0);
    if (root < 0) return root;
    volume->node_cluster[root] = volume->root;
    for (unsigned node = first; node < vfs->count; node++) {
        if (vfs->node[node].type != VF_DIR) continue;
        result = fat32_add_children(volume, vfs, node, first);
        if (result) {
            for (unsigned i = first; i < vfs->count; i++) {
                vfs->node[i].type = 0;
                volume->node_cluster[i] = 0;
            }
            vfs->count = first;
            return result;
        }
    }
    return 0;
}

#endif
