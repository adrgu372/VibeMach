#include "rng-core.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint32_t ctrl,status,clock_us,ready_after,reads,writes,data_reads;
static int repeat,ignore_enable,stuck;
static uint32_t rd(unsigned off){
 reads++;
 if(off==RNG_CTRL)return ctrl;
 if(off==RNG_STATUS)return status|((ctrl&1u)&&!stuck&&clock_us>=ready_after?1u<<24:0u);
 assert(off==RNG_DATA);assert(ctrl&1u);assert(!stuck&&clock_us>=ready_after);
 data_reads++;return repeat?0x12345678:0x12345678+data_reads;
}
static void wr(unsigned off,uint32_t v){writes++;if(off==RNG_CTRL){if(!ignore_enable)ctrl=v;}else {assert(off==RNG_STATUS);status=v;}}
static uint32_t now(void){return clock_us;}
static void pause_mock(void){clock_us+=1000;}
static void wipe(void *p,size_t n){memset(p,0,n);}
static struct rng_io io={rd,wr,now,pause_mock,wipe};
static void reset(void){ctrl=status=clock_us=ready_after=reads=writes=data_reads=0;repeat=ignore_enable=stuck=0;}
static int zero(uint8_t *p,size_t n){for(size_t i=0;i<n;i++)if(p[i])return 0;return 1;}
int main(void){
 uint8_t bytes[32];struct rng_state s={0};reset();ready_after=750000;
 rng_begin(&s,&io);assert(ctrl==1&&status==0x40000&&writes==2&&clock_us==0);
 assert(rng_get(&s,&io,bytes,32)==0&&s.words==8&&s.wait_us==750000&&data_reads==8);assert(bytes[0]==0x79&&bytes[3]==0x12);
 assert(rng_get(&s,&io,bytes,3)==0&&data_reads==9&&writes==2);
 printf("PASS early warmup + delayed FIFO (750ms), partial word and no restart\n");
 reset();s=(struct rng_state){0};ctrl=1;status=0x80000;rng_begin(&s,&io);assert(writes==0&&ctrl==1&&status==0x80000);assert(rng_get(&s,&io,bytes,32)==0);puts("PASS preserve firmware-enabled RNG");
 reset();s=(struct rng_state){0};stuck=1;memset(bytes,0xaa,32);assert(rng_get(&s,&io,bytes,32)==RNG_TIMEOUT&&s.wait_us==5000000&&zero(bytes,32)&&data_reads==0);stuck=0;assert(rng_get(&s,&io,bytes,32)==0&&writes==2);puts("PASS empty FIFO timeout, wipe and retry without reset");
 reset();s=(struct rng_state){0};repeat=1;memset(bytes,0xaa,32);assert(rng_get(&s,&io,bytes,32)==RNG_REPEAT&&zero(bytes,32)&&s.failed);repeat=0;memset(bytes,0xaa,32);assert(rng_get(&s,&io,bytes,32)==RNG_REPEAT&&zero(bytes,32)&&data_reads==2);puts("PASS repeated word latches fault and wipes output");
 reset();s=(struct rng_state){0};ignore_enable=1;memset(bytes,0xaa,32);assert(rng_get(&s,&io,bytes,32)==RNG_DISABLED&&zero(bytes,32)&&data_reads==0);puts("PASS disabled hardware fails closed");
 reset();s=(struct rng_state){0};assert(rng_get(&s,&io,bytes,4)==0);stuck=1;memset(bytes,0xaa,32);assert(rng_get(&s,&io,bytes,32)==RNG_TIMEOUT&&s.wait_us==500000&&zero(bytes,32));puts("PASS post-start timeout fails closed");
 return 0;
}
