#ifndef VM_BLOCK_H
#define VM_BLOCK_H
#include <stdint.h>
#include <stddef.h>
#define BC_SLOTS 16u
#define BLOCK_SECTOR_SIZE 512u

enum bio_op { BIO_READ, BIO_WRITE, BIO_FLUSH };
typedef uint64_t bio_id;
typedef void (*bio_callback)(bio_id id, int status, void *context);

struct bio {
    enum bio_op op;
    uint64_t sector;
    const unsigned char *data; /* WRITE input, copied during submission */
    bio_callback complete;
    void *context;
};

/* A successful submit transfers ownership of a device slot to the caller.
 * Reap releases it after completion. An abandoned slot retains its DMA storage
 * until completion and suppresses notification that has not been dispatched. */
struct block_async {
    int (*submit)(void *ctx, const struct bio *bio, bio_id *id);
    int (*reap)(void *ctx, bio_id id, unsigned char *out);
    int (*abandon)(void *ctx, bio_id id);
};

struct blockdev {
    uint64_t sectors;
    int (*read_sector)(void *, uint64_t, unsigned char *);
    void *ctx;
    int (*write_sector)(void *, uint64_t, const unsigned char *);
    int (*flush)(void *);
    const struct block_async *async;
};
struct bc_line {
    uint64_t lba;
    unsigned valid, refs, dirty;
    unsigned char data[BLOCK_SECTOR_SIZE];
};

struct blockcache {
    struct blockdev dev;
    struct bc_line line[BC_SLOTS];
    unsigned hits, misses, hand, write_failed;
};

static inline uint16_t le16(const unsigned char *p){return (uint16_t)p[0]|(uint16_t)p[1]<<8;}
static inline uint32_t le32(const unsigned char *p){return (uint32_t)le16(p)|(uint32_t)le16(p+2)<<16;}
static inline uint64_t le64(const unsigned char *p){return (uint64_t)le32(p)|(uint64_t)le32(p+4)<<32;}

/* Calls are serialized by the filesystem worker. A reference pins the
 * associated buffer across copy operations and forbids eviction. */
static inline struct bc_line *bc_lookup(struct blockcache *c, uint64_t lba) {
    for (unsigned i = 0; i < BC_SLOTS; i++)
        if (c->line[i].valid && c->line[i].lba == lba) return &c->line[i];
    return 0;
}

static inline void bc_write_failure(struct blockcache *c) {
    c->write_failed = 1;
    for (unsigned i = 0; i < BC_SLOTS; i++) {
        struct bc_line *line = &c->line[i];
        if (line->dirty) line->valid = 0;
        line->dirty = 0;
    }
}

/* JBD2 uses the same durable barriers but writes journal sectors through
 * the cache immediately. Staged data survives until the barrier succeeds;
 * after an uncertain write, fence writes and invalidate tentative contents. */
static inline int bc_flush(struct blockcache *c) {
    if (c->write_failed) return -5;
    if (!c->dev.write_sector || !c->dev.flush) return -30;
    for (unsigned i = 0; i < BC_SLOTS; i++)
        if (c->line[i].dirty && c->line[i].refs) return -16;
    int result = 0;
    for (unsigned i = 0; i < BC_SLOTS; i++) {
        struct bc_line *line = &c->line[i];
        if (line->dirty && c->dev.write_sector(c->dev.ctx, line->lba, line->data)) {
            result = -5;
            break;
        }
    }
    if (!result && c->dev.flush(c->dev.ctx)) result = -5;
    if (result) bc_write_failure(c);
    else for (unsigned i = 0; i < BC_SLOTS; i++) c->line[i].dirty = 0;
    return result;
}

static inline struct bc_line *bc_victim(struct blockcache *c) {
    for (unsigned n = 0; n < BC_SLOTS; n++) {
        unsigned i = (c->hand + n) % BC_SLOTS;
        struct bc_line *line = &c->line[i];
        if (line->refs || line->dirty) continue;
        c->hand = (i + 1) % BC_SLOTS;
        return line;
    }
    return 0;
}

static inline int bc_reserve(struct blockcache *c, struct bc_line **out) {
    struct bc_line *line = bc_victim(c);
    if (!line) {
        unsigned can_flush = 0;
        for (unsigned i = 0; i < BC_SLOTS; i++)
            if (!c->line[i].refs && c->line[i].dirty) can_flush = 1;
        if (!can_flush) return -11;
        int result = bc_flush(c);
        if (result) return result;
        line = bc_victim(c);
        if (!line) return -11;
    }
    line->valid = 0;
    *out = line;
    return 0;
}

static inline int bc_pin(struct blockcache *c, uint64_t lba, struct bc_line **out) {
    if (lba >= c->dev.sectors) return -5;
    struct bc_line *line = bc_lookup(c, lba);
    if (line) c->hits++;
    else {
        c->misses++;
        int result = bc_reserve(c, &line);
        if (result) return result;
        if (c->dev.read_sector(c->dev.ctx, lba, line->data)) return -5;
        line->lba = lba;
        line->valid = 1;
    }
    if (line->refs == UINT32_MAX) return -75;
    line->refs++;
    *out = line;
    return 0;
}

static inline void bc_unpin(struct bc_line *line) {
    line->refs--;
}

static inline int bc_read(struct blockcache *c, uint64_t off, void *dst, size_t n) {
    if (c->dev.sectors > UINT64_MAX / BLOCK_SECTOR_SIZE ||
        off > c->dev.sectors * BLOCK_SECTOR_SIZE ||
        n > c->dev.sectors * BLOCK_SECTOR_SIZE - off) return -5;
    unsigned char *p = dst;
    while (n) {
        unsigned offset = off % BLOCK_SECTOR_SIZE;
        size_t count = BLOCK_SECTOR_SIZE - offset;
        if (count > n) count = n;
        struct bc_line *line;
        int result = bc_pin(c, off / BLOCK_SECTOR_SIZE, &line);
        if (result) return result;
        for (size_t j = 0; j < count; j++) p[j] = line->data[offset + j];
        bc_unpin(line);
        p += count;
        off += count;
        n -= count;
    }
    return 0;
}

static inline int bc_stage_sector(struct blockcache *c, uint64_t lba, const unsigned char *p) {
    if (c->write_failed || lba >= c->dev.sectors) return -5;
    if (!c->dev.write_sector || !c->dev.flush) return -30;
    struct bc_line *line = bc_lookup(c, lba);
    if (line && line->refs) return -16;
    if (!line) {
        int result = bc_reserve(c, &line);
        if (result) return result;
    }
    for (unsigned i = 0; i < BLOCK_SECTOR_SIZE; i++) line->data[i] = p[i];
    line->lba = lba;
    line->valid = 1;
    line->dirty = 1;
    return 0;
}

/* Journal sectors bypass staging. Invalidating before submission prevents
 * readers from observing a cached predecessor after a partial device write. */
static inline int bc_write_sector(struct blockcache *c, uint64_t lba, const unsigned char *p) {
    if (c->write_failed || lba >= c->dev.sectors) return -5;
    if (!c->dev.write_sector || !c->dev.flush) return -30;
    struct bc_line *line = bc_lookup(c, lba);
    if (line) {
        if (line->refs || line->dirty) return -16;
        line->valid = 0;
    }
    if (!c->dev.write_sector(c->dev.ctx, lba, p)) return 0;
    bc_write_failure(c);
    return -5;
}
struct partition {uint64_t start,count; unsigned kind;}; /* 0 raw, 1 MBR, 2 GPT */
static inline uint32_t crc32_bytes(uint32_t crc,const unsigned char *p,unsigned n){while(n--){crc^=*p++;for(unsigned k=0;k<8;k++)crc=(crc>>1)^(0xedb88320u&(0u-(crc&1)));}return crc;}
static inline int block_gpt(struct blockcache *c,struct partition *p){
    unsigned char h[512],e[128];if(bc_read(c,512,h,512))return -5;
    if(le64(h)!=0x5452415020494645ULL||le32(h+8)!=0x10000||le64(h+24)!=1||le64(h+32)!=c->dev.sectors-1)return -22;
    unsigned size=le32(h+12);uint32_t expected=le32(h+16);if(size<92||size>512||le32(h+20))return -22;
    for(unsigned i=16;i<20;i++)h[i]=0;
    if((~crc32_bytes(~0u,h,size))!=expected)return -22;
    uint64_t first=le64(h+40),last=le64(h+48),table=le64(h+72);unsigned count=le32(h+80),esz=le32(h+84);uint32_t want=le32(h+88),crc=~0u;
    if(first<2||last<first||last>=c->dev.sectors-1||!count||count>128||esz!=128||table<2||table>=first||((uint64_t)count*esz+511)/512>first-table)return -22;
    const unsigned char linux_guid[16]={0xaf,0x3d,0xc6,0x0f,0x83,0x84,0x72,0x47,0x8e,0x79,0x3d,0x69,0xd8,0x47,0x7d,0xe4};
    struct partition candidate={0};for(unsigned i=0;i<count;i++){if(bc_read(c,table*512+(uint64_t)i*128,e,128))return -5;crc=crc32_bytes(crc,e,128);unsigned match=1;for(unsigned j=0;j<16;j++)if(e[j]!=linux_guid[j])match=0;if(!match)continue;
        uint64_t a=le64(e+32),b=le64(e+40);if(a<first||b<a||b>last)return -22;if(!candidate.count)candidate=(struct partition){a,b-a+1,2};}
    if(~crc!=want)return -22;
    if(!candidate.count)return -2;
    *p=candidate;return 0;
}
static inline int block_partition(struct blockcache *c,struct partition *p){
    unsigned char b[512],magic[2];if(c->dev.sectors<4||bc_read(c,1080,magic,2))return -5;
    if(le16(magic)==0xef53){*p=(struct partition){0,c->dev.sectors,0};return 0;}
    if(bc_read(c,0,b,sizeof(b))||le16(b+510)!=0xaa55)return -22;
    for(unsigned i=0;i<4;i++){const unsigned char *e=b+446+i*16;if(e[4]==0xee)return block_gpt(c,p);}
    for(unsigned i=0;i<4;i++){const unsigned char *e=b+446+i*16;if(e[4]!=0x83)continue;uint64_t a=le32(e+8),n=le32(e+12);if(!a||!n||a>=c->dev.sectors||n>c->dev.sectors-a)return -22;*p=(struct partition){a,n,1};return 0;}return -2;
}
#endif
