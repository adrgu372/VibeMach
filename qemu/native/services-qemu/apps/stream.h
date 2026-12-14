#ifndef U_STREAM_H
#define U_STREAM_H
#define STREAM_BYTES 1536u
#define STREAM_CHUNK 128u
static inline unsigned stream_chunk(unsigned pos){
    if(pos>=STREAM_BYTES)return 0;
    unsigned remaining=STREAM_BYTES-pos;
    return remaining<STREAM_CHUNK?remaining:STREAM_CHUNK;
}
#endif
