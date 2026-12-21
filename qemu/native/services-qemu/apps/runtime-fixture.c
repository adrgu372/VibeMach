#include "vibe/libc.h"
#include "lib.h"
#define SHARE_ADDR (VM_ANON_BASE+32u*VM_ANON_PAGE_BYTES)
static void check(int ok,unsigned n){if(!ok){vibe_printf("[RUNTIME] FAIL step %u errno %d\n",n,vibe_errno);vibe_exit(1);}}
static void random_exact(unsigned char *p,unsigned n,unsigned step){for(unsigned tries=0;n&&tries<300;tries++){long r=vibe_getrandom(p,n);if(r>0){n-=(unsigned)r;p+=r;}else{check(r==-1&&vibe_errno==11,step);vibe_nanosleep(10000000);}}check(!n,step);}
int main(int argc,char **argv,char **envp){
 check(argc==4&&!strcmp(argv[0],"/bin/runtime-fixture")&&!strcmp(argv[1],"two words")&&!strcmp(argv[2],"")&&!strcmp(argv[3],"end")&&!argv[4]&&envp==vibe_environ,1);
 check(vibe_getenv("TERM")&&!strcmp(vibe_getenv("TERM"),"vt100")&&vibe_getenv("PATH")&&!strcmp(vibe_getenv("PATH"),"/bin:/sbin"),2);
 char *a=vibe_malloc(37),*b=vibe_calloc(11,7);check(a&&b&&((uintptr_t)a&15)==0,3);for(unsigned j=0;j<77;j++)check(!b[j],4);memset(a,'x',37);a=vibe_realloc(a,20000);check(a&&a[36]=='x',5);vibe_free(a);vibe_free(b);check(!vibe_calloc(SIZE_MAX,2)&&vibe_errno==12,6);
 char txt[32];check(vibe_snprintf(txt,sizeof(txt),"%05d %llx %s",-42,0x1234ULL,"ok")==13&&!strcmp(txt,"-0042 1234 ok"),7);
 unsigned char x[32],y[32];random_exact(x,sizeof(x),8);random_exact(y,sizeof(y),9);check(memcmp(x,y,sizeof(x))!=0,10);check(vibe_getrandom((void*)0x40080000,4)==-1&&vibe_errno==14,11);
 print("[RUNTIME] PASS CRT argc/argv/envp, heap/realloc, formatting and VirtIO entropy\n");
 unsigned f[2];struct vm_termios attr;check(!vibe_pty_open(f)&&!vibe_tcgetattr(f[1],&attr)&&!attr.flags,12);attr.flags=VM_TTY_FLAGS;check(!vibe_tcsetattr(f[1],&attr),13);check(vibe_write(f[0],"ab\177c\r",5)==5,14);check(vibe_read(f[1],txt,sizeof(txt))==3&&!memcmp(txt,"ac\n",3),15);check(vibe_read(f[0],txt,sizeof(txt))==8&&!memcmp(txt,"ab\b \bc\r\n",8),16);check(vibe_write(f[0],"\004",1)==1&&vibe_read(f[1],txt,sizeof(txt))==0,17);check(vibe_write(f[1],"hi\n",3)==3&&vibe_read(f[0],txt,sizeof(txt))==4&&!memcmp(txt,"hi\r\n",4),18);check(!vibe_close(f[0])&&!vibe_close(f[1]),19);print("[TERMIOS] PASS native canonical PTY, echo and EOF\n");
 char *child[]={(char*)"/bin/runtime-child",(char*)"readonly",0},*env[]={(char*)"VIBE_TEST=yes",0};
 volatile uint32_t *page=vibe_map_any(4096);check(page!=0,20);page[0]=0x11223344;page[1023]=0x55667788;
 long h=vibe_spawn_suspended(child[0],child,env);check(h>0&&vibe_child_control(h,VM_CHILD_SUSPENDED)==1,21);
 struct vm_share sh={(uintptr_t)page,SHARE_ADDR,4096,VM_PROT_READ,0};check(!vibe_share_child(h,&sh),22);check(vibe_share_child(h,&sh)==-1&&vibe_errno==17,23);check(!vibe_unmap((void*)page,4096)&&!vibe_child_control(h,VM_CHILD_RESUME)&&vibe_wait(h)==0,24);check(vibe_share_child(h,&sh)==-1&&vibe_errno==3,25);
 page=vibe_map_any(4096);check(page!=0,26);*page=0x10203040;child[1]=(char*)"writable";h=vibe_spawn_suspended(child[0],child,env);check(h>0,27);sh.source=(uintptr_t)page;sh.protection=VM_PROT_READ|VM_PROT_WRITE;check(!vibe_share_child(h,&sh)&&!vibe_child_control(h,VM_CHILD_RESUME)&&vibe_wait(h)==0&&*page==0xdeadbeef,28);check(!vibe_unmap((void*)page,4096),29);print("[SHM] PASS suspended launch, shared read-only and writable frames, reference lifetime\n");
 const char copied[] = "Bună, VibeMach!";
 check(vibe_clipboard_get(0,0)==0&&vibe_clipboard_set(copied,sizeof(copied)-1)==sizeof(copied)-1,40);
 check(vibe_clipboard_get(txt,1)==-1&&vibe_errno==34&&
       vibe_clipboard_set((const void*)0x40080000,2)==-1&&vibe_errno==14,41);
 child[1]=(char*)"clipboard";h=vibe_spawn(child[0],child,env);
 check(h>0&&vibe_wait(h)==0&&vibe_clipboard_get(txt,sizeof(txt))==6&&!memcmp(txt,"copiat",6),42);
 check(vibe_clipboard_set(0,0)==0&&vibe_clipboard_get(0,0)==0,43);
 print("[CLIPBOARD] PASS cross-process copy and paste, bounds and clear\n");
 long disk=vibe_open("/disk/persist.txt",VM_O_WRITE);check(disk>=0,30);check(!vibe_restrict(VM_CAP_SPAWN)&&vibe_caps()==VM_CAP_SPAWN,31);check(vibe_restrict(VM_CAP_ALL)==-1&&vibe_errno==13,32);check(vibe_write((unsigned)disk,"x",1)==-1&&vibe_errno==13&&!vibe_close((unsigned)disk),33);check(vibe_mkdir("/disk/no-access")==-1&&vibe_errno==13,34);check(vibe_udp_bind(0)==-1&&vibe_errno==13&&vibe_getrandom(x,1)==-1&&vibe_errno==13,35);struct vm_display_info d;check(vibe_display_open(&d)==-1&&vibe_errno==13,36);check(call(VM_SYS_MOUNT_DISK,VM_DISK_UNMOUNT,0,0)==-13,37);
 child[1]=(char*)"restricted";h=vibe_spawn(child[0],child,env);check(h>0&&vibe_wait(h)==0,38);check(!vibe_restrict(0)&&vibe_spawn(child[0],child,env)==-1&&vibe_errno==13,39);print("[SANDBOX] PASS irreversible capability drop, disk mutation denial and child inheritance\n");return 0;
}
