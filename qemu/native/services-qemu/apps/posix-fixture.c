#include "vibe/libc.h"
#include "lib.h"
static void check(int ok,unsigned step){if(!ok){print("[POSIX] FAIL step ");number(step);print(" errno ");number(vibe_errno);print("\n");vibe_exit(1);}}
static int exact(unsigned f,void *b,unsigned n,int writing){unsigned char *p=b;while(n){long r=writing?vibe_write(f,p,n):vibe_read(f,p,n);if(r<=0)return -1;p+=r;n-=(unsigned)r;}return 0;}
void _start(void){char b[128],x[73],path[64];struct vm_stat st,ls;struct vm_winsize size;unsigned pair[2];
 check(vibe_getcwd(path,sizeof(path))&&!strcmp(path,"/"),1);
 check(!vibe_chdir("/disk")&&!vibe_mkdir("posixdir")&&!vibe_chdir("posixdir"),2);
 check(!vibe_getcwd(path,1)&&vibe_errno==34&&vibe_getcwd(path,sizeof(path))&&!strcmp(path,"/disk/posixdir"),3);
 check(call(52,(uintptr_t)"note",(uintptr_t)"native-sdk",10)==0&&!vibe_symlink("note","link")&&!vibe_symlink("posixdir","../dirlink"),4);
 check(!vibe_lstat("link",&ls)&&(ls.mode&0xf000)==0xa000&&ls.size==4&&!vibe_stat("link",&st)&&(st.mode&0xf000)==0x8000&&st.size==10,5);
 memset(b,'X',sizeof(b));check(vibe_readlink("link",b,3)==3&&!memcmp(b,"not",3)&&b[3]=='X',6);
 long f=vibe_open("../dirlink/./link",VM_O_READ);check(f>=0&&vibe_read((unsigned)f,b,sizeof(b))==10&&!memcmp(b,"native-sdk",10)&&!vibe_close((unsigned)f),7);
 check(!vibe_symlink("missing","dangling")&&vibe_open("dangling",VM_O_READ)==-1&&vibe_errno==2&&!vibe_lstat("dangling",&ls),8);
 check(!vibe_symlink("cycle","cycle")&&vibe_stat("cycle",&st)==-1&&vibe_errno==40,9);
 check(vibe_chdir("note/..")<0&&vibe_errno==20&&vibe_readlink("note",b,sizeof(b))==-1&&vibe_errno==22,10);
 check(call(VM_SYS_MOUNT_DISK,VM_DISK_UNMOUNT,0,0)==-16&&vibe_rmdir("../posixdir")==-1&&vibe_errno==16,11);
 check(!vibe_unlink("cycle")&&!vibe_unlink("dangling")&&!vibe_unlink("../dirlink"),12);
 check(vibe_pty_open((unsigned*)0x40080000)==-1&&vibe_errno==14&&!vibe_pty_open(pair),13);
 check(!vibe_fstat(pair[0],&st)&&(st.mode&0xf000)==0x2000&&vibe_lseek(pair[0],0,0)==-1&&vibe_errno==29,14);
 check(vibe_isatty(0)&&vibe_isatty(pair[0])&&vibe_isatty(pair[1])&&!vibe_tty_getsize(pair[1],&size)&&size.rows==24&&size.cols==80,22);
 size=(struct vm_winsize){40,120,0,0};check(!vibe_tty_setsize(pair[0],&size)&&!vibe_tty_getsize(pair[1],&size)&&size.rows==40&&size.cols==120,23);
 size.rows=0;check(vibe_tty_setsize(pair[0],&size)==-1&&vibe_errno==22,24);
 check(vibe_spawn_pty("/bin/pty-echo",pair[0])==-1&&vibe_errno==9,15);
 long h=vibe_spawn_pty("/bin/pty-echo",pair[1]);check(h>0&&!vibe_close(pair[1]),16);
 check(!exact(pair[0],b,11,0)&&!memcmp(b,"readystderr",11),17);
 for(unsigned k=0;k<20;k++){for(unsigned j=0;j<sizeof(x);j++)x[j]=(char)(k*11+j);check(!exact(pair[0],x,sizeof(x),1)&&!exact(pair[0],b,sizeof(x),0)&&!memcmp(b,x,sizeof(x)),18);}
 check(vibe_wait(h)==0&&vibe_read(pair[0],b,1)==0&&vibe_write(pair[0],b,1)==-1&&vibe_errno==32&&!vibe_close(pair[0]),19);
 check(!vibe_pty_open(pair)&&!vibe_close(pair[0])&&!vibe_close(pair[1]),20);
 check(!vibe_chdir("..")&&vibe_getcwd(path,sizeof(path))&&!strcmp(path,"/disk")&&!vibe_chdir("/"),21);
 /* Keep the relative symlink for the reboot and independent Linux fsck. */
 print("[POSIX] PASS cwd, relative paths, symlink/lstat/readlink and SDK errno\n");
 print("[PTY] PASS duplex child stdio, blocking stream, EOF, EPIPE and reuse\n");vibe_exit(0);
}
