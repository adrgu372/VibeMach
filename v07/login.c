// SPDX-License-Identifier: GPL-3.0-only
#define _GNU_SOURCE
#include <unistd.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "abi/thread_calls.h"
extern long vm_musl_native(unsigned,uint64_t,uint64_t,uint64_t);
static const struct account {const char *name,*hash;unsigned uid;} users[]={
#include "accounts.inc"
};
static void wipe(void *ptr,size_t n){
    volatile unsigned char *p=ptr;
    while(n--)*p++=0;
}
static int line(char *s,unsigned max,int show){
    unsigned n=0;
    int bad=0;
    for(;;){
        char ch;
        // The raw console read does not echo, even before a tty exists.
        long r=vm_musl_native(42,0,(uintptr_t)&ch,1);
        if(r==-11){usleep(10000);continue;}
        if(r!=1)_exit(1);
        if(ch=='\r'||ch=='\n')break;
        if(ch==8||ch==127){
            if(n){s[--n]=0;if(show)write(1,"\b \b",3);}
        }else if(!ch||n>=max)bad=1;
        else {s[n++]=ch;if(show)write(1,&ch,1);}
    }
    write(1,"\n",1);s[n]=0;return !bad&&n;
}
#include "login-ui.h"
int main(void){
    if(getpid()!=1)return 1;
    int graphical=graphic_open(),failed=0;
    for(;;){
        char name[32],pass[73];
        const struct account *found=NULL;
        int valid=1;
        if(graphical){
            graphic_password(pass,failed);
            found=&users[selected];
            strcpy(name,found->name);
        }else{
            write(1,"login: ",7);
            valid=line(name,31,1);
            write(1,"password: ",10);
            valid &= line(pass,72,0);
            for(unsigned i=0;i<NUSERS;i++)
                if(!strcmp(name,users[i].name))found=users+i;
        }
        const char *hash=found?found->hash:users[0].hash;
        char *got=crypt(pass,hash);
        wipe(pass,sizeof pass);
        unsigned diff=0;
        if(!got||strlen(got)!=60)diff=1;
        else for(unsigned j=0;j<60;j++)diff|=got[j]^hash[j];
        if(!valid||!found||diff){failed=1;puts("Login incorrect");fflush(stdout);sleep(2);continue;}
        if(graphical){display(VM_SYS_DISPLAY_CLOSE,NULL);free(panel);}
        if(vm_musl_native(VM_SYS_LOGIN,found->uid,0,0))return 1;
        printf("Session %s uid=%u\n",name,getuid());fflush(stdout);
        char user[40];snprintf(user,sizeof user,"USER=%s",name);
        char *args[]={"/sbin/init",NULL},*env[]={user,"PATH=/bin:/disk",NULL};
        execve("/sbin/session",args,env);
        perror("session");return 1;
    }
}
