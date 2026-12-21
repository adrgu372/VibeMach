#include "vibe/libc.h"
#include "lib.h"
#define SHARE_ADDR (VM_ANON_BASE+32u*VM_ANON_PAGE_BYTES)
int main(int argc,char **argv,char **envp){
 if(argc!=2||!argv[0]||argv[2]||!envp||!vibe_getenv("VIBE_TEST")||strcmp(vibe_getenv("VIBE_TEST"),"yes"))return 1;
 if(!strcmp(argv[1],"readonly")){
    volatile uint32_t *p=(volatile uint32_t*)(uintptr_t)SHARE_ADDR;
    if(p[0]!=0x11223344||p[1023]!=0x55667788)return 2;
    if(call(VM_SYS_PROTECT,SHARE_ADDR,4096,VM_PROT_READ|VM_PROT_WRITE)!=-13)return 3;
    if(vibe_unmap((void*)(uintptr_t)SHARE_ADDR,4096))return 4;
 }else if(!strcmp(argv[1],"writable")){
    volatile uint32_t *p=(volatile uint32_t*)(uintptr_t)SHARE_ADDR;if(*p!=0x10203040)return 5;*p=0xdeadbeef;
 }else if(!strcmp(argv[1],"clipboard")){
    static const char from_parent[] = "Bună, VibeMach!";
    char text[sizeof(from_parent)];
    if (vibe_clipboard_get(0,0)!=sizeof(from_parent)-1 ||
        vibe_clipboard_get(text,sizeof(text))!=sizeof(from_parent)-1 ||
        memcmp(text,from_parent,sizeof(from_parent)-1) ||
        vibe_clipboard_set("copiat",6)!=6) return 10;
 }else if(!strcmp(argv[1],"restricted")){
    if(vibe_caps()!=VM_CAP_SPAWN||vibe_restrict(VM_CAP_ALL)!=-1||vibe_errno!=13)return 6;
    if(vibe_open("/disk/persist.txt",VM_O_WRITE)!=-1||vibe_errno!=13)return 7;
    long fd=vibe_open("/disk/persist.txt",VM_O_READ);if(fd<0||vibe_close((unsigned)fd))return 8;
    if (vibe_clipboard_get(0,0)!=-1 || vibe_errno!=13 || vibe_clipboard_set("x",1)!=-1 ||
        vibe_errno!=13) return 11;
 }else return 9;
 return 0;
}
