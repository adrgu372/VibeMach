/* SHA-256 compression constants and round structure adapted from the
 * LibTomCrypt SHA-256 implementation by Tom St Denis, bundled in VibeOS.
 * Free for all purposes without any express guarantee it works.
 * Standalone freestanding streaming wrapper; no libc required.
 */
#ifndef SSH_PROBE_SHA256_H
#define SSH_PROBE_SHA256_H
#include <stdint.h>
#include <stddef.h>
typedef struct { uint32_t h[8]; uint64_t len; unsigned used; uint8_t b[64]; } ssh_sha256;
static const uint32_t sha256_k[64] = {
    0x428a2f98UL, 0x71374491UL, 0xb5c0fbcfUL, 0xe9b5dba5UL, 0x3956c25bUL,
    0x59f111f1UL, 0x923f82a4UL, 0xab1c5ed5UL, 0xd807aa98UL, 0x12835b01UL,
    0x243185beUL, 0x550c7dc3UL, 0x72be5d74UL, 0x80deb1feUL, 0x9bdc06a7UL,
    0xc19bf174UL, 0xe49b69c1UL, 0xefbe4786UL, 0x0fc19dc6UL, 0x240ca1ccUL,
    0x2de92c6fUL, 0x4a7484aaUL, 0x5cb0a9dcUL, 0x76f988daUL, 0x983e5152UL,
    0xa831c66dUL, 0xb00327c8UL, 0xbf597fc7UL, 0xc6e00bf3UL, 0xd5a79147UL,
    0x06ca6351UL, 0x14292967UL, 0x27b70a85UL, 0x2e1b2138UL, 0x4d2c6dfcUL,
    0x53380d13UL, 0x650a7354UL, 0x766a0abbUL, 0x81c2c92eUL, 0x92722c85UL,
    0xa2bfe8a1UL, 0xa81a664bUL, 0xc24b8b70UL, 0xc76c51a3UL, 0xd192e819UL,
    0xd6990624UL, 0xf40e3585UL, 0x106aa070UL, 0x19a4c116UL, 0x1e376c08UL,
    0x2748774cUL, 0x34b0bcb5UL, 0x391c0cb3UL, 0x4ed8aa4aUL, 0x5b9cca4fUL,
    0x682e6ff3UL, 0x748f82eeUL, 0x78a5636fUL, 0x84c87814UL, 0x8cc70208UL,
    0x90befffaUL, 0xa4506cebUL, 0xbef9a3f7UL, 0xc67178f2UL
};
static uint32_t sh_ror(uint32_t x,unsigned n) { return (x>>n)|(x<<(32-n)); }
static void sh_block(ssh_sha256 *c) {
    uint32_t w[64],s[8];
    for(unsigned i=0;i<16;i++) { const uint8_t *p=c->b+4*i; w[i]=((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3]; }
    for(unsigned i=16;i<64;i++){uint32_t a=w[i-15],b=w[i-2];w[i]=w[i-16]+(sh_ror(a,7)^sh_ror(a,18)^(a>>3))+w[i-7]+(sh_ror(b,17)^sh_ror(b,19)^(b>>10));}
    for(unsigned i=0;i<8;i++)s[i]=c->h[i];
    for(unsigned i=0;i<64;i++) {
        uint32_t a=s[0], e=s[4];
        uint32_t t1=s[7]+(sh_ror(e,6)^sh_ror(e,11)^sh_ror(e,25))+(s[6]^(e&(s[5]^s[6])))+sha256_k[i]+w[i];
        uint32_t t2=(sh_ror(a,2)^sh_ror(a,13)^sh_ror(a,22))+((a&s[1])|(a&s[2])|(s[1]&s[2]));
        for(unsigned j=7;j;j--)s[j]=s[j-1];
        s[4]+=t1; s[0]=t1+t2;
    }
    for(unsigned i=0;i<8;i++)c->h[i]+=s[i];
    crypto_wipe(w,sizeof(w));crypto_wipe(s,sizeof(s));
}
static void sh_init(ssh_sha256 *c) {
    static const uint32_t iv[8]={0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    for(unsigned i=0;i<8;i++)c->h[i]=iv[i];c->len=0;c->used=0;
}
static void sh_update(ssh_sha256 *c,const void *data,size_t n) {
    const uint8_t *p=data;c->len+=n;
    while(n--){c->b[c->used++]=*p++;if(c->used==64){sh_block(c);c->used=0;}}
}
static void sh_final(ssh_sha256 *c,uint8_t out[32]) {
    uint64_t bits=c->len*8;c->b[c->used++]=128;
    if(c->used>56){while(c->used<64)c->b[c->used++]=0;sh_block(c);c->used=0;}
    while(c->used<56)c->b[c->used++]=0;
    for(unsigned i=0;i<8;i++)c->b[56+i]=(uint8_t)(bits>>(56-8*i));sh_block(c);
    for(unsigned i=0;i<32;i++)out[i]=(uint8_t)(c->h[i/4]>>(24-8*(i%4)));
    crypto_wipe(c,sizeof(*c));
}
#endif
