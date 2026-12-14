#ifndef VIBEMACH_EXTENT_RUN_H
#define VIBEMACH_EXTENT_RUN_H

struct ex_run { unsigned start, blocks; };

/* Prefer the smallest run able to satisfy the entire request, preserving
 * larger runs. If none can, return the largest available fragment. */
static inline struct ex_run ex_pick_run(const unsigned char *bitmap, unsigned first,
                                        unsigned end, unsigned wanted) {
    struct ex_run best = {0};
    if (!wanted) return best;
    for (unsigned i = first; i < end;) {
        if (bitmap[i / 8] & (1u << (i % 8))) { i++; continue; }
        unsigned start = i;
        do { i++; } while (i < end && !(bitmap[i / 8] & (1u << (i % 8))));
        unsigned length = i - start;
        if (length == wanted) return (struct ex_run){start, length};
        if ((length > wanted && (best.blocks < wanted || length < best.blocks)) ||
            (length < wanted && best.blocks < length))
            best = (struct ex_run){start, length};
    }
    if (best.blocks > wanted) best.blocks = wanted;
    return best;
}

#endif
