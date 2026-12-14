#ifndef VIBE_RNG_CORE_H
#define VIBE_RNG_CORE_H
#include <stdint.h>
#include <stddef.h>
/* Hardware-only entropy. The platform supplies ordered MMIO and a monotonic
 * timer. Timeouts are retryable, but a repeated word is a sticky health fault.
 * Do not substitute timing jitter, MAC addresses, or a deterministic PRNG. */
enum { RNG_CTRL=0, RNG_STATUS=4, RNG_DATA=8 };
enum { RNG_OK=0, RNG_TIMEOUT=-1, RNG_REPEAT=-2, RNG_DISABLED=-3, RNG_ARG=-4 };
struct rng_io {
 uint32_t (*read)(unsigned);
 void (*write)(unsigned,uint32_t);
 uint32_t (*now)(void);
 void (*pause)(void);
 void (*wipe)(void *,size_t);
};
struct rng_state {
 uint32_t last,words,ctrl,status,wait_us;
 int started,have,failed,rc;
};
static void rng_begin(struct rng_state *s,const struct rng_io *io){
 if(s->started)return;
 s->ctrl=io->read(RNG_CTRL);
 /* The boot firmware may already have warmed up this peripheral. Do not
  * disable a running generator or overwrite its warm-up state. */
 if(!(s->ctrl&1u)){
   io->write(RNG_STATUS,0x40000u);
   io->write(RNG_CTRL,s->ctrl|1u);
 }
 s->ctrl=io->read(RNG_CTRL);s->status=io->read(RNG_STATUS);
 s->started=1;
}
static int rng_get(struct rng_state *s,const struct rng_io *io,void *dst,unsigned len){
 if(!dst||len>4096)return RNG_ARG;
 if(!len)return RNG_OK;
 rng_begin(s,io);
 uint8_t *p=dst;unsigned n=len;uint32_t t=io->now();
 s->rc=RNG_OK;
 if(s->failed){s->rc=RNG_REPEAT;goto fail;}
 while(n){
   uint32_t start=io->now(),limit=s->have?500000u:5000000u;
   for(;;){
     s->ctrl=io->read(RNG_CTRL);
     if(!(s->ctrl&1u)){s->rc=RNG_DISABLED;goto fail;}
     s->status=io->read(RNG_STATUS);
     if(s->status>>24)break;
     if((uint32_t)(io->now()-start)>=limit){s->rc=RNG_TIMEOUT;goto fail;}
     io->pause();
   }
   uint32_t w=io->read(RNG_DATA);
   if(s->have&&w==s->last){s->failed=1;s->rc=RNG_REPEAT;goto fail;}
   s->last=w;s->have=1;s->words++;
   for(unsigned i=0;i<4&&n;i++,n--){*p++=(uint8_t)w;w>>=8;}
 }
 s->status=io->read(RNG_STATUS);s->wait_us=io->now()-t;
 return RNG_OK;
fail:
 io->wipe(dst,len);s->wait_us=io->now()-t;return s->rc;
}
#endif
