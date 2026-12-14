#ifndef VIBEMACH_FDT_H
#define VIBEMACH_FDT_H

#include <stddef.h>
#include <stdint.h>

#define FDT_HEADER_SIZE 40u
#define FDT_MAX_DEPTH 24u

enum fdt_token {
    FDT_NODE = 1,
    FDT_END_NODE = 2,
    FDT_PROPERTY = 3,
    FDT_NOP = 4,
    FDT_END = 9,
};

struct fdt_view {
    const unsigned char *structure, *strings, *reservations;
    size_t structure_size, strings_size, total_size, reservation_count;
};

struct fdt_cursor {
    const struct fdt_view *view;
    size_t offset;
    uint32_t children;
    unsigned depth, seen_root, done;
};

struct fdt_event {
    enum fdt_token type;
    unsigned depth;
    const char *name;
    const unsigned char *data;
    size_t length;
};

static inline uint32_t fdt_word(const unsigned char *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static inline uint64_t fdt_pair(const unsigned char *p) {
    return (uint64_t)fdt_word(p) << 32 | fdt_word(p + 4);
}

static inline int fdt_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

static inline size_t fdt_strlen(const unsigned char *p, size_t limit) {
    size_t length = 0;
    while (length < limit && p[length]) length++;
    return length;
}

static inline int fdt_interval(size_t total, size_t start, size_t length) {
    return start >= FDT_HEADER_SIZE && start <= total && length <= total - start;
}

static inline int fdt_overlap(size_t a, size_t an, size_t b, size_t bn) {
    return an && bn && a < b + bn && b < a + an;
}

/* The caller bounds the physical mapping before supplying it. The parser
 * accepts v17-compatible blobs and reads all fields as big-endian bytes. */
static inline int fdt_open(struct fdt_view *view, const void *blob, size_t capacity) {
    if (!view || !blob || capacity < FDT_HEADER_SIZE) return -22;
    const unsigned char *base = blob;
    size_t total = fdt_word(base + 4);
    size_t structure = fdt_word(base + 8);
    size_t strings = fdt_word(base + 12);
    size_t reserve = fdt_word(base + 16);
    unsigned version = fdt_word(base + 20), compatible = fdt_word(base + 24);
    size_t strings_size = fdt_word(base + 32), structure_size = fdt_word(base + 36);
    if (fdt_word(base) != UINT32_C(0xd00dfeed) || total > capacity ||
        version < 17 || compatible > 17 || compatible > version ||
        structure % 4 || structure_size % 4 || structure_size < 12 ||
        reserve % 8 || !fdt_interval(total, reserve, 16) ||
        !fdt_interval(total, structure, structure_size) ||
        !fdt_interval(total, strings, strings_size) ||
        fdt_overlap(structure, structure_size, strings, strings_size)) return -22;

    size_t reservation_count = 0;
    for (size_t offset = reserve; ; offset += 16) {
        if (!fdt_interval(total, offset, 16) ||
            fdt_overlap(offset, 16, structure, structure_size) ||
            fdt_overlap(offset, 16, strings, strings_size)) return -22;
        uint64_t address = fdt_pair(base + offset);
        uint64_t size = fdt_pair(base + offset + 8);
        if (!address && !size) break;
        if (size > UINT64_MAX - address) return -22;
        reservation_count++;
    }
    *view = (struct fdt_view){
        .structure = base + structure, .strings = base + strings,
        .reservations = base + reserve, .structure_size = structure_size,
        .strings_size = strings_size, .total_size = total, .reservation_count = reservation_count
    };
    return 0;
}

/* One event per call, zero after FDT_END, negative errno for malformed
 * grammar. Property names and values are views into the immutable blob. */
static inline int fdt_next(struct fdt_cursor *cursor, struct fdt_event *event) {
    const struct fdt_view *view = cursor->view;
    if (cursor->done) return 0;
    for (;;) {
        size_t left = view->structure_size - cursor->offset;
        if (left < 4) return -22;
        const unsigned char *pos = view->structure + cursor->offset;
        unsigned token = fdt_word(pos);
        cursor->offset += 4;
        pos += 4;
        left -= 4;
        *event = (struct fdt_event){ .type = token };
        switch (token) {
        case FDT_NOP:
            continue;
        case FDT_NODE: {
            size_t length = fdt_strlen(pos, left);
            if (length == left || cursor->depth >= FDT_MAX_DEPTH ||
                (!cursor->depth && (length || cursor->seen_root)) ||
                (cursor->depth && !length)) return -22;
            size_t padded = (length + 4) & ~(size_t)3;
            if (padded > left) return -22;
            if (cursor->depth) cursor->children |= UINT32_C(1) << (cursor->depth - 1);
            cursor->children &= ~(UINT32_C(1) << cursor->depth);
            event->depth = cursor->depth++;
            event->name = (const char *)pos;
            cursor->seen_root = 1;
            cursor->offset += padded;
            return 1;
        }
        case FDT_PROPERTY: {
            if (!cursor->depth || left < 8 ||
                (cursor->children & (UINT32_C(1) << (cursor->depth - 1)))) return -22;
            size_t length = fdt_word(pos), name = fdt_word(pos + 4);
            if (length > left - 8 || name >= view->strings_size) return -22;
            size_t name_left = view->strings_size - name;
            size_t name_length = fdt_strlen(view->strings + name, name_left);
            if (!name_length || name_length == name_left) return -22;
            size_t padded = (length + 3) & ~(size_t)3;
            if (padded > left - 8) return -22;
            event->depth = cursor->depth - 1;
            event->name = (const char *)view->strings + name;
            event->data = pos + 8;
            event->length = length;
            cursor->offset += 8 + padded;
            return 1;
        }
        case FDT_END_NODE:
            if (!cursor->depth) return -22;
            event->depth = --cursor->depth;
            return 1;
        case FDT_END:
            if (!cursor->seen_root || cursor->depth || left) return -22;
            cursor->done = 1;
            return 1;
        default:
            return -22;
        }
    }
}

static inline int fdt_string_has(const struct fdt_event *event, const char *value) {
    unsigned found = 0;
    const unsigned char *p = event->data;
    size_t left = event->length;
    while (left) {
        size_t length = fdt_strlen(p, left);
        if (!length || length == left) return -22;
        found |= fdt_eq((const char *)p, value);
        p += length + 1;
        left -= length + 1;
    }
    return (int)found;
}

static inline int fdt_register(const struct fdt_event *event, unsigned ac, unsigned sc,
                               uint64_t *address, uint64_t *size) {
    if (!ac || ac > 2 || !sc || sc > 2 ||
        event->length < 4u * (ac + sc) || event->length % (4u * (ac + sc))) return -22;
    const unsigned char *base = event->data;
    *address = ac == 2 ? fdt_pair(base) : fdt_word(base);
    base += 4 * ac;
    *size = sc == 2 ? fdt_pair(base) : fdt_word(base);
    return !*size || *size > UINT64_MAX - *address ? -22 : 0;
}

#endif
