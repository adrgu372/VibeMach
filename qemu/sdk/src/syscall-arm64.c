#include "vibe/libc.h"
#include "abi/posix_calls.h"
#include "abi/socket_calls.h"
int vibe_errno;
static long native(unsigned n,uint64_t a,uint64_t b,uint64_t c){register uint64_t x0 asm("x0")=a,x1 asm("x1")=b,x2 asm("x2")=c,x8 asm("x8")=n;asm volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory");return (long)x0;}
static long checked(long n){if(n<0){vibe_errno=(int)-n;return -1;}return n;}
long vibe_open(const char *p,unsigned f){return checked(native(40,(uintptr_t)p,f,0));}
long vibe_open_flags(const char *p,unsigned f,unsigned mode){return checked(native(VM_SYS_OPEN_COMPAT,(uintptr_t)p,f,mode));}
int vibe_chmod(const char *p,unsigned mode){return (int)checked(native(VM_SYS_CHMOD,(uintptr_t)p,mode,0));}
int vibe_rename(const char *a,const char *b){return (int)checked(native(57,(uintptr_t)a,(uintptr_t)b,0));}
int vibe_ftruncate(unsigned fd,uint64_t len){return (int)checked(native(VM_SYS_POSIX_FTRUNCATE,fd,len,0));}
long vibe_close(unsigned f){return checked(native(41,f,0,0));}
/* Native stream/read syscall limits are 4 KiB. Short returns are part of
 * the interface; clients can loop, as with POSIX read and write. */
long vibe_read(unsigned f,void *b,size_t n){return checked(native(42,f,(uintptr_t)b,n>4096?4096:n));}
long vibe_write(unsigned f,const void *b,size_t n){return checked(native(43,f,(uintptr_t)b,n>4096?4096:n));}
long vibe_readdir(unsigned f,char *b,size_t n){return checked(native(VM_SYS_READDIR,f,(uintptr_t)b,n));}
int vibe_create(const char *p,const void *b,size_t n){return (int)checked(native(VM_SYS_CREATE,(uintptr_t)p,(uintptr_t)b,n));}
int vibe_replace_file(const char *p,const void *b,size_t n){return (int)checked(native(VM_SYS_REPLACE_FILE,(uintptr_t)p,(uintptr_t)b,n));}
int64_t vibe_lseek(unsigned f,int64_t off,unsigned w){return checked(native(44,f,(uint64_t)off,w));}
int vibe_stat(const char *p,struct vm_stat *s){return (int)checked(native(VM_SYS_STAT,(uintptr_t)p,(uintptr_t)s,0));}
int vibe_lstat(const char *p,struct vm_stat *s){return (int)checked(native(VM_SYS_LSTAT,(uintptr_t)p,(uintptr_t)s,0));}
int vibe_fstat(unsigned f,struct vm_stat *s){return (int)checked(native(VM_SYS_FSTAT,f,(uintptr_t)s,0));}
int vibe_chdir(const char *p){return (int)checked(native(VM_SYS_CHDIR,(uintptr_t)p,0,0));}
char *vibe_getcwd(char *p,size_t n){return checked(native(VM_SYS_GETCWD,(uintptr_t)p,n,0))<0?0:p;}
int vibe_symlink(const char *target,const char *p){return (int)checked(native(VM_SYS_SYMLINK,(uintptr_t)target,(uintptr_t)p,0));}
long vibe_readlink(const char *p,char *b,size_t n){return checked(native(VM_SYS_READLINK,(uintptr_t)p,(uintptr_t)b,n));}
int vibe_unlink(const char *p){return (int)checked(native(54,(uintptr_t)p,0,0));}
int vibe_mkdir(const char *p){return (int)checked(native(53,(uintptr_t)p,0,0));}
int vibe_rmdir(const char *p){return (int)checked(native(55,(uintptr_t)p,0,0));}
int vibe_pty_open(unsigned fds[2]){return (int)checked(native(VM_SYS_PTY_OPEN,(uintptr_t)fds,0,0));}
int vibe_isatty(unsigned f){return checked(native(VM_SYS_ISATTY,f,0,0))>0;}
int vibe_tty_getsize(unsigned f,struct vm_winsize *s){return (int)checked(native(VM_SYS_TTY_GETSIZE,f,(uintptr_t)s,0));}
int vibe_tty_setsize(unsigned f,const struct vm_winsize *s){return (int)checked(native(VM_SYS_TTY_SETSIZE,f,(uintptr_t)s,0));}
long vibe_spawn_pty(const char *p,unsigned slave){return checked(native(VM_SYS_SPAWN_PTY,(uintptr_t)p,slave,0));}
long vibe_wait_nohang(long h){return checked(native(VM_SYS_WAIT_NOHANG,(uint64_t)h,0,0));}
long vibe_wait(long h){return checked(native(32,(uint64_t)h,0,0));}
long vibe_port_create(void){return checked(native(VM_SYS_PORT_CREATE,0,0,0));}
int vibe_port_send(long p,uint64_t v){return (int)checked(native(VM_SYS_PORT_SEND,(uint64_t)p,v,0));}
int vibe_port_receive(long p,uint64_t *v,unsigned t){return (int)checked(native(VM_SYS_PORT_RECEIVE,(uint64_t)p,(uintptr_t)v,t));}
int vibe_port_destroy(long p){return (int)checked(native(VM_SYS_PORT_DESTROY,(uint64_t)p,0,0));}
long vibe_port_copy_send(long p,long h){return checked(native(VM_SYS_PORT_COPY_SEND,(uint64_t)p,(uint64_t)h,0));}
long vibe_port_dead_name(void){return checked(native(VM_SYS_PORT_DEAD_NAME,0,0,0));}
void vibe_exit(int n){native(0,(uint64_t)n,0,0);for(;;){}}

static long launch(const char *path,char *const argv[],char *const envp[],uint64_t terminal,unsigned flags){
 struct vm_launch r={.flags=flags};if(!argv||!argv[0]){vibe_errno=22;return -1;}
 while(r.argc<VM_ARG_MAX&&argv[r.argc]){r.argv[r.argc]=(uintptr_t)argv[r.argc];r.argc++;}
 if(argv[r.argc]){vibe_errno=7;return -1;}
 if(envp){while(r.envc<VM_ARG_MAX&&envp[r.envc]){r.envp[r.envc]=(uintptr_t)envp[r.envc];r.envc++;}if(envp[r.envc]){vibe_errno=7;return -1;}}
 return checked(native(VM_SYS_SPAWN_ARGS,(uintptr_t)path,(uintptr_t)&r,terminal));
}
long vibe_spawn(const char *p,char *const a[],char *const e[]){return launch(p,a,e,UINT64_MAX,0);}
long vibe_spawn_terminal(const char *p,char *const a[],char *const e[],unsigned fd){return launch(p,a,e,fd,0);}
void *vibe_map_any(size_t n){long r=checked(native(VM_SYS_MAP_ANY,n,VM_PROT_READ|VM_PROT_WRITE,0));return r<0?0:(void*)(uintptr_t)r;}
int vibe_unmap(void *p,size_t n){return (int)checked(native(VM_SYS_UNMAP,(uintptr_t)p,n,0));}
int vibe_tcgetattr(unsigned f,struct vm_termios *a){return (int)checked(native(VM_SYS_TTY_GETATTR,f,(uintptr_t)a,0));}
int vibe_tcsetattr(unsigned f,const struct vm_termios *a){return (int)checked(native(VM_SYS_TTY_SETATTR,f,(uintptr_t)a,0));}
int vibe_restrict(unsigned m){return (int)checked(native(VM_SYS_RESTRICT,m,0,0));}
unsigned vibe_caps(void){return (unsigned)native(VM_SYS_CAPS,0,0,0);}
long vibe_getrandom(void *b,size_t n){return checked(native(VM_SYS_GETRANDOM,(uintptr_t)b,n,0));}
int vibe_clock_get(unsigned id,struct vm_time *t){return (int)checked(native(VM_SYS_CLOCK_GET,id,(uintptr_t)t,0));}
int vibe_nanosleep(uint64_t ns){return (int)checked(native(VM_SYS_NANOSLEEP,ns,0,0));}

int vibe_net_info(struct vm_net_info *i){return (int)checked(native(VM_SYS_NET_INFO,(uintptr_t)i,0,0));}
long vibe_udp_bind(unsigned p){return checked(native(VM_SYS_UDP_BIND,p,0,0));}
long vibe_udp_send(long h,const struct vm_udp_packet *p){return checked(native(VM_SYS_UDP_SEND,(uint64_t)h,(uintptr_t)p,0));}
long vibe_udp_recv(long h,struct vm_udp_packet *p){return checked(native(VM_SYS_UDP_RECV,(uint64_t)h,(uintptr_t)p,0));}
int vibe_udp_close(long h){return (int)checked(native(VM_SYS_UDP_CLOSE,(uint64_t)h,0,0));}
int vibe_wifi_status(struct vm_wifi_status *s){return (int)checked(native(VM_SYS_WIFI_STATUS,(uintptr_t)s,0,0));}
int vibe_wifi_scan(struct vm_wifi_scan *s){return (int)checked(native(VM_SYS_WIFI_SCAN,(uintptr_t)s,0,0));}
int vibe_wifi_join(const struct vm_wifi_join *j){return (int)checked(native(VM_SYS_WIFI_JOIN,(uintptr_t)j,0,0));}
int vibe_wifi_leave(void){return (int)checked(native(VM_SYS_WIFI_LEAVE,0,0,0));}

long vibe_spawn_suspended(const char *p,char *const a[],char *const e[]){return launch(p,a,e,UINT64_MAX,VM_LAUNCH_SUSPENDED);}
int vibe_child_control(long h,unsigned op){return (int)checked(native(VM_SYS_CHILD_CONTROL,(uint64_t)h,op,0));}
int vibe_share_child(long h,const struct vm_share *r){return (int)checked(native(VM_SYS_SHARE_CHILD,(uint64_t)h,(uintptr_t)r,0));}
int vibe_display_open(struct vm_display_info *i){return (int)checked(native(VM_SYS_DISPLAY_OPEN,(uintptr_t)i,0,0));}
int vibe_display_blit(const struct vm_display_blit *r){return (int)checked(native(VM_SYS_DISPLAY_BLIT,(uintptr_t)r,0,0));}
int vibe_display_present(void){return (int)checked(native(VM_SYS_DISPLAY_PRESENT,0,0,0));}
int vibe_display_close(void){return (int)checked(native(VM_SYS_DISPLAY_CLOSE,0,0,0));}
int vibe_display_configure(unsigned width,unsigned height,unsigned fps){for(unsigned t=0;t<250;t++){long r=native(VM_SYS_DISPLAY_CONFIGURE,width,height,fps);if(r>=0){vibe_errno=0;return (int)r;}if(r!=-11){vibe_errno=(int)-r;return -1;}if(t==249)break;vibe_nanosleep(2000000);}vibe_errno=11;return -1;}
int vibe_input_info(struct vm_input_info *i){return (int)checked(native(VM_SYS_INPUT_INFO,(uintptr_t)i,0,0));}
int vibe_input_read(struct vm_input_event *e){return (int)checked(native(VM_SYS_INPUT_READ,(uintptr_t)e,0,0));}
long vibe_clipboard_set(const void *p,size_t n){return checked(native(VM_SYS_CLIPBOARD_SET,(uintptr_t)p,n,0));}
long vibe_clipboard_get(void *p,size_t n){return checked(native(VM_SYS_CLIPBOARD_GET,(uintptr_t)p,n,0));}

long vibe_tcp_connect(uint32_t ip,unsigned port){return checked(native(VM_SYS_TCP_CONNECT,ip,port,0));}
int vibe_tcp_status(long h){return (int)checked(native(VM_SYS_TCP_STATUS,(uint64_t)h,0,0));}
long vibe_tcp_write(long h,const void *p,size_t n){return checked(native(VM_SYS_TCP_WRITE,(uint64_t)h,(uintptr_t)p,n>VM_TCP_IO_MAX?VM_TCP_IO_MAX:n));}
long vibe_tcp_read(long h,void *p,size_t n){return checked(native(VM_SYS_TCP_READ,(uint64_t)h,(uintptr_t)p,n>VM_TCP_IO_MAX?VM_TCP_IO_MAX:n));}
long vibe_tcp_listen(unsigned port){return checked(native(VM_SYS_TCP_LISTEN,port,0,0));}
long vibe_tcp_accept(long h){return checked(native(VM_SYS_TCP_ACCEPT,(uint64_t)h,0,0));}
int vibe_tcp_drain(long h){return (int)checked(native(VM_SYS_TCP_DRAIN,(uint64_t)h,0,0));}
int vibe_tcp_close(long h){return (int)checked(native(VM_SYS_TCP_CLOSE,(uint64_t)h,0,0));}

int vibe_dhcp_start(void){return (int)checked(native(VM_SYS_DHCP_START,0,0,0));}
int vibe_dhcp_static(void){return (int)checked(native(VM_SYS_DHCP_STATIC,0,0,0));}
int vibe_dhcp_info(struct vm_dhcp_info *p){return (int)checked(native(VM_SYS_DHCP_INFO,(uintptr_t)p,0,0));}
int vibe_net_stats(struct vm_net_stats *p){return (int)checked(native(VM_SYS_NET_STATS,(uintptr_t)p,0,0));}
