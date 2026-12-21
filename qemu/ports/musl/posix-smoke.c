/* SPDX-License-Identifier: GPL-3.0-only */
/* Same source is compiled by GCC on the host and TinyCC in VibeMach.
 * No shell simulation: exercises public musl POSIX calls in EL0. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
static void check(int ok,const char *label){
    if(!ok){fprintf(stderr,"POSIX FAIL %s errno=%d\n",label,errno);_exit(100);}
}
#ifndef VIBE_POSIX_SOURCE
#define VIBE_POSIX_SOURCE "/etc/posix-smoke.c"
#endif
static volatile int private_global=11;
int main(int argc,char **argv){
    if(argc==3&&!strcmp(argv[1],"--child")){
        const char *v=getenv("VIBE_EXEC_TEST");
        check(v&&!strcmp(v,"works"),"exec environment");
        int fd=atoi(argv[2]);
        errno=0;check(fcntl(fd,F_GETFD)==-1&&errno==EBADF,"exec closes CLOEXEC");
        check(write(STDOUT_FILENO,"exec-ok",7)==7,"exec redirected stdout");
        return 7;
    }
    int fd=open(VIBE_POSIX_SOURCE,O_RDONLY),pos;
    check(fd>=0,"open");
    int dupfd=dup(fd);check(dupfd>=0,"dup");
    char c=0;
    check(read(fd,&c,1)==1&&lseek(dupfd,0,SEEK_CUR)==1,"dup shared position");
    check(fcntl(dupfd,F_SETFD,FD_CLOEXEC)==0&&fcntl(fd,F_GETFD)==0,"descriptor flags independent");
    check(close(dupfd)==0,"dup close");
    int p[2];check(pipe2(p,O_NONBLOCK|O_CLOEXEC)==0,"pipe2");
    struct pollfd q={p[0],POLLIN,0};
    check(poll(&q,1,0)==0&&q.revents==0,"empty pipe poll");
    errno=0;check(read(p[0],&c,1)==-1&&errno==EAGAIN,"nonblocking empty pipe");
    check(write(p[1],"x",1)==1&&poll(&q,1,0)==1&&(q.revents&POLLIN),"pipe poll data");
    check(read(p[0],&c,1)==1&&c=='x',"pipe data");
    check(close(p[1])==0&&poll(&q,1,0)==1&&(q.revents&POLLHUP)&&read(p[0],&c,1)==0,"pipe HUP and EOF");
    check(close(p[0])==0,"pipe reader close");

    unsigned char *mem=mmap(0,8192,PROT_READ|PROT_WRITE,MAP_PRIVATE|MAP_ANONYMOUS,-1,0);
    check(mem!=MAP_FAILED,"private mmap");mem[0]=42;
    check(pipe(p)==0,"fork pipe");
    int gate[2];check(pipe(gate)==0,"fork gate");
    pid_t parent=getpid(),child=fork();check(child>=0,"fork");
    if(child==0){
        check(getppid()==parent&&getpid()!=parent,"child PID");
        check(private_global==11&&mem[0]==42&&mem[4096]==0,"child private initial memory");
        mem[0]=99;mem[4096]=27;private_global=13;
        check(close(p[0])==0&&close(gate[1])==0,"child closes unused endpoints");
        check(read(gate[0],&c,1)==1,"child blocking read");
        check(close(gate[0])==0,"child closes gate");
        check(read(fd,&c,1)==1,"inherited file");
        char *badargs[]={"missing",0};
        errno=0;check(execve("/bin/no-posix-file",badargs,0)==-1&&errno==ENOENT,"failed exec retains image");
        int closefd=fcntl(fd,F_DUPFD_CLOEXEC,10);check(closefd>=10,"F_DUPFD_CLOEXEC");
        char fdbuf[16];snprintf(fdbuf,sizeof fdbuf,"%d",closefd);
        check(dup2(p[1],STDOUT_FILENO)==STDOUT_FILENO,"dup2 stdout");
        check(close(p[1])==0&&close(fd)==0,"close child descriptors");
        char *newargv[]={argv[0],"--child",fdbuf,0};
        char *newenv[]={"VIBE_EXEC_TEST=works",0};
        execve(argv[0],newargv,newenv);
        check(0,"execve self");
    }
    check(close(p[1])==0&&close(gate[0])==0,"parent closes unused endpoints");
    check(waitpid(child,&pos,WNOHANG)==0,"waitpid WNOHANG");
    check(write(gate[1],"g",1)==1&&close(gate[1])==0,"release child");
    q.fd=p[0];q.events=POLLIN;q.revents=0;
    check(poll(&q,1,5000)==1&&(q.revents&POLLIN),"poll waits for child");
    char out[8]={0};unsigned total=0;
    while(total<7){ssize_t n=read(p[0],out+total,7-total);check(n>0,"read child output");total+=(unsigned)n;}
    check(!strcmp(out,"exec-ok"),"exec output");
    check(read(p[0],&c,1)==0&&close(p[0])==0,"inherited pipe EOF");
    check(waitpid(-1,&pos,0)==child&&WIFEXITED(pos)&&WEXITSTATUS(pos)==7,"wait normal status");
    check(lseek(fd,0,SEEK_CUR)==2,"fork shared file position");
    check(private_global==11&&mem[0]==42&&mem[4096]==0,"parent retains private memory");
    check(munmap(mem,8192)==0&&close(fd)==0,"memory/fd cleanup");
    errno=0;check(waitpid(child,&pos,0)==-1&&errno==ECHILD,"reaped child");
    child=fork();check(child>=0,"fork signal child");
    if(!child){for(;;)sleep(1);}
    check(kill(child,SIGTERM)==0&&waitpid(child,&pos,0)==child&&WIFSIGNALED(pos)&&WTERMSIG(pos)==SIGTERM,"default signal exit");
    puts("VIBEMACH POSIX PROCESS AND FD PASS");
    return 0;
}
