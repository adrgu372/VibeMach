#define _GNU_SOURCE
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <stdint.h>
#include <errno.h>
#include <pwd.h>
#include <grp.h>
#include <string.h>
#include "../source/qemu/native/services-qemu/abi/thread_calls.h"
extern long vm_musl_native(unsigned,uint64_t,uint64_t,uint64_t);
#define CHECK(c) do{if(!(c)){printf("FAIL %d errno %d\n",__LINE__,errno);return 1;}}while(0)
int main(int argc,char **argv){
    CHECK(argc==2);
    unsigned id=atoi(argv[1]);
    CHECK(getuid()==id&&geteuid()==id&&getgid()==id&&getegid()==id);
    struct passwd *pw=getpwuid(id);
    CHECK(pw&&pw->pw_uid==id&&!strcmp(pw->pw_name,id==0?"root":id==1000?"test":"alice"));
    CHECK(getgrgid(id)!=NULL);
    CHECK(vm_musl_native(VM_SYS_LOGIN,0,0,0)==-1);
    pid_t pid=fork();CHECK(pid>=0);
    if(!pid)_exit(getuid()!=id);
    int status;CHECK(waitpid(pid,&status,0)==pid&&!status);
    if(id==1000){
        int fd=open("/disk/private",O_RDWR|O_CREAT|O_EXCL,0600);
        CHECK(fd>=0);
        struct stat st;CHECK(!fstat(fd,&st)&&st.st_uid==id);
        CHECK(!close(fd));
    }else{
        int fd=open("/disk/private",O_RDONLY);
        if(id==0){CHECK(fd>=0);close(fd);}
        else {CHECK(fd<0&&errno==EACCES);CHECK(chmod("/disk/private",0644)<0);
            CHECK(rename("/disk/private","/disk/bad")<0);
            CHECK(unlink("/disk/private")<0);
            CHECK(link("/disk/private","/disk/link")<0);
            CHECK(open("/sbin/init",O_RDONLY)<0);}
    }
    puts("IDENTITY PASS");return 0;
}
