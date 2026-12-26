// SPDX-License-Identifier: GPL-3.0-only
#define _GNU_SOURCE
#include <pthread.h>
#include <semaphore.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#define C(x) do{if(!(x)){printf("POSIX FAIL line %d\n",__LINE__);exit(1);}}while(0)
static pthread_once_t once=PTHREAD_ONCE_INIT;
static pthread_rwlock_t rw=PTHREAD_RWLOCK_INITIALIZER;
static pthread_spinlock_t spin;
static pthread_key_t key;
static sem_t gate;
static atomic_int init,dtors,clean;
static int total,updates;
static void setup(void){init++;}
static void drop(void *v){if(v==&key)dtors++;}
static void cleanup(void *p){(void)p;clean++;}
static void *job(void *v){
    C(!pthread_once(&once,setup));
    C(!pthread_setspecific(key,&key));
    C(!sem_wait(&gate));
    for(int i=0;i<50;i++){
        C(!pthread_rwlock_wrlock(&rw));total++;C(!pthread_rwlock_unlock(&rw));
        C(!pthread_rwlock_rdlock(&rw));C(total>0);C(!pthread_rwlock_unlock(&rw));
        C(!pthread_spin_lock(&spin));updates++;C(!pthread_spin_unlock(&spin));
    }
    C(pthread_getspecific(key)==&key);
    return v;
}
static void *cancel_job(void *arg){
    pthread_cleanup_push(cleanup,arg);
    sem_post(&gate);
    for(;;){pthread_testcancel();sched_yield();}
    pthread_cleanup_pop(0);
    return NULL;
}
int main(void){
    pthread_t t[4];
    C(!pthread_spin_init(&spin,PTHREAD_PROCESS_PRIVATE));
    C(!pthread_key_create(&key,drop));
    C(!sem_init(&gate,0,0));
    for(int i=0;i<4;i++)C(!pthread_create(t+i,NULL,job,NULL));
    for(int i=0;i<4;i++)C(!sem_post(&gate));
    for(int i=0;i<4;i++)C(!pthread_join(t[i],NULL));
    C(init==1&&dtors==4&&total==200&&updates==200);
    puts("RWLOCK TSD SEM SPIN ONCE PASS");fflush(stdout);
    C(!pthread_create(t,NULL,cancel_job,NULL));C(!sem_wait(&gate));
    C(!pthread_cancel(*t));
    void *result;C(!pthread_join(*t,&result));C(result==PTHREAD_CANCELED&&clean==1);
    C(!pthread_key_delete(key));C(!pthread_rwlock_destroy(&rw));
    C(!pthread_spin_destroy(&spin));C(!sem_destroy(&gate));
    puts("CANCEL PASS");return 0;
}
