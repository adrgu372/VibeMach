// SPDX-License-Identifier: GPL-3.0-only
#define _GNU_SOURCE
#include <pthread.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <errno.h>
#include <unistd.h>
#include <stdlib.h>
#include <stdatomic.h>
#include "../browser-port/native/neon-span.h"
#define CHECK(c) do { if(!(c)){printf("FAIL line %d errno %d\n",__LINE__,errno);exit(1);} }while(0)
static pthread_barrier_t barrier;
static _Thread_local int local=-1;
static atomic_uint seen;
static void *worker(void *arg){
    int cpu=(int)(uintptr_t)arg;
    cpu_set_t s;
    CHECK(local==-1);
    local=cpu;
    CPU_ZERO(&s);CPU_SET(cpu,&s);
    CHECK(!sched_setaffinity(0,sizeof s,&s));
    pthread_barrier_wait(&barrier);
    for(int j=0;j<64;j++){
        sched_yield();
        CHECK(local==cpu && sched_getcpu()==cpu);
    }
    atomic_fetch_or(&seen,1u<<cpu);
    return arg;
}
int main(void){
    cpu_set_t all,zero;
    CPU_ZERO(&zero);
    CHECK(!sched_getaffinity(0,sizeof all,&all));
    CHECK(sched_setaffinity(0,sizeof zero,&zero)<0 && errno==EINVAL);
    int n=CPU_COUNT(&all);
    CHECK(n>0&&n<=4);
    pthread_t t[4];
    CHECK(!pthread_barrier_init(&barrier,NULL,n));
    for(unsigned i=0;i<n;i++)CHECK(!pthread_create(t+i,NULL,worker,(void*)(uintptr_t)i));
    for(unsigned i=0;i<n;i++){void *v;CHECK(!pthread_join(t[i],&v)&&(uintptr_t)v==i);}
    CHECK(seen==(1u<<n)-1&&local==-1);
    CHECK(!pthread_barrier_destroy(&barrier));
    printf("SMP PASS mask=%x uid=%u\n",seen,getuid());
    uint32_t buf[19];
    for(unsigned a=0;a<256;a++){
        unsigned color=(a<<24)|0x1256ed;
        for(int i=0;i<19;i++)buf[i]=i*1234567u;
        CHECK(vw_span(buf+1,17,color)==16);
        CHECK(!buf[0]&&buf[17]==17*1234567u);
        for(unsigned i=1;i<=16;i++){
            unsigned v=0xff000000;
            for(int j=0;j<24;j+=8)v|=((((color>>j)&255)*a+(((i*1234567u)>>j)&255)*(255-a)+127)/255)<<j;
            CHECK(buf[i]==v);
        }
    }
    puts("NEON PASS");
}
