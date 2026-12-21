/* SPDX-License-Identifier: GPL-3.0-only */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <unistd.h>
#include <sys/stat.h>
#include <dirent.h>
#include <sys/mman.h>
#include <pthread.h>
static _Thread_local int cookie=17;
static void check(int ok,const char *msg){if(!ok){fprintf(stderr,"MUSL FULL FAIL: %s errno=%d\n",msg,errno);exit(1);}}
static void thread_check(int rc,const char *msg){if(rc){errno=rc;check(0,msg);}}
static void *dummy(void *x){
    check(cookie==17,"worker static TLS");
    cookie=37;
    return x;
}
int main(int argc,char **argv,char **env){
    (void)env;check(argc>=1&&argv[0],"argv");check(cookie==17,"static TLS");cookie++;
    char *p=malloc(128);check(p!=NULL,"malloc");strcpy(p,"musl native");check(strlen(p)==11,"string");
    p=realloc(p,256);check(p&&strcmp(p,"musl native")==0,"realloc");free(p);
    FILE *f=fopen("/etc/motd","r");check(f!=NULL,"fopen");char buf[128];check(fgets(buf,sizeof buf,f)!=NULL,"fgets");check(fclose(f)==0,"fclose");
    struct stat s;check(stat("/etc/motd",&s)==0&&s.st_size>0,"stat");
    DIR *d=opendir("/bin");check(d!=NULL,"opendir");check(readdir(d)!=NULL,"readdir");check(closedir(d)==0,"closedir");
    errno=0;f=fopen("/not-existing-musl-test","r");check(!f&&errno==ENOENT,"errno");
    /* The legacy 256 KiB anonymous window has room for a bounded worker
       stack. The extended-image thread-smoke tests default stack sizes
       and four workers, condition variables, join and detach. */
    pthread_attr_t attr;pthread_t tid;void *ret=NULL;
    thread_check(pthread_attr_init(&attr),"pthread_attr_init");
    thread_check(pthread_attr_setstacksize(&attr,64u*1024u),"pthread_attr_setstacksize");
    thread_check(pthread_create(&tid,&attr,dummy,&cookie),"pthread_create");
    thread_check(pthread_attr_destroy(&attr),"pthread_attr_destroy");
    thread_check(pthread_join(tid,&ret),"pthread_join");
    check(ret==&cookie&&cookie==18,"thread result and independent TLS");
    puts("MUSL FULL SMOKE PASS");return 0;
}
