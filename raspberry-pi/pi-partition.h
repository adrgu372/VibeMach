#ifndef VM_PI_PARTITION_H
#define VM_PI_PARTITION_H
/* An intentionally strict two-primary MBR layout: FAT32 firmware first,
 * EXT4 data second; never expose the boot partition or MBR to EXT4 writes. */
#include <stdint.h>
#include "block.h"
struct pi_slice { uint64_t first, count; };
static inline int pi_data_slice(const unsigned char sector[512], uint64_t capacity, struct pi_slice *out) {
    if (!out || le16(sector+510)!=0xaa55) return -22;
    struct pi_slice boot={0},data={0};
    for (unsigned i=0;i<4;i++) {
        const unsigned char *e=sector+446+16*i;
        unsigned type=e[4]; uint64_t first=le32(e+8),count=le32(e+12);
        if (!type) { if(first||count)return -22; continue; }
        if ((e[0]&&e[0]!=0x80)||!first||!count||first>=capacity||count>capacity-first||first+count-1>UINT32_MAX)return -22;
        if (type==0x0b||type==0x0c) { if(boot.count)return -22; boot=(struct pi_slice){first,count}; }
        else if(type==0x83) { if(data.count)return -22; data=(struct pi_slice){first,count}; }
        else return -95; /* refuse extended/GPT/unknown cards in this profile */
    }
    if (!boot.count||!data.count) return -19;
    if (boot.first+boot.count>data.first) return -22;
    *out=data; return 0;
}
static inline int pi_slice_lba(const struct pi_slice *s, uint64_t logical, uint64_t *physical) {
    if (!s||!physical||logical>=s->count||s->first>UINT64_MAX-logical) return -22;
    *physical=s->first+logical; return 0;
}
#endif
