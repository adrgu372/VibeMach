#include "lib.h"
#include "stream.h"
/* Independent EL0 producer. The only inherited descriptor is stdout; the
 * kernel grants only SEND right to the port passed as the initial argument. */
void _start(uint64_t port){
    uint64_t value=0;
    if(!port||call(65,port,0,0)!=-13||call(64,port,(uintptr_t)&value,0)!=-13)exit(1);
    if(call(63,port,0x12345678,0)||call(62,0,0,0)<0)exit(2); /* intentionally left open: process exit reclaims */
    unsigned char b[STREAM_CHUNK];for(unsigned pos=0;pos<STREAM_BYTES;){unsigned n=stream_chunk(pos);for(unsigned j=0;j<n;j++)b[j]=(unsigned char)((pos+j)%251);long r=write(1,b,n);if(r<=0||r>(long)n)exit(3);pos+=(unsigned)r;}
    exit(0);
}
