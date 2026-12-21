/* SPDX-License-Identifier: GPL-3.0-only */
#define main native_sshd_main
#include "apps/sshd.c"
#undef main
#include <assert.h>
#include <stdio.h>
int vibe_errno;
static uint8_t wire[65536],disk_bytes[MAX_FILE];static unsigned wire_n,disk_n,disk_present,fd_pos,dir_pos,creates;
int vibe_printf(const char *fmt,...){(void)fmt;return 0;}
int vibe_snprintf(char *p,size_t n,const char *fmt,...){va_list a;va_start(a,fmt);int rc=vsnprintf(p,n,fmt,a);va_end(a);return rc;}
int vibe_clock_get(unsigned c,struct vm_time *t){(void)c;*t=(struct vm_time){0};return 0;}
int vibe_nanosleep(uint64_t n){(void)n;return 0;}
long vibe_getrandom(void *p,size_t n){memset(p,0xab,n);return (long)n;}
long vibe_tcp_read(long h,void *p,size_t n){(void)h;(void)p;(void)n;return 0;}
long vibe_tcp_write(long h,const void *p,size_t n){(void)h;assert(n<=sizeof(wire)-wire_n);memcpy(wire+wire_n,p,n);wire_n+=(unsigned)n;return (long)n;}
int vibe_lstat(const char *p,struct vm_stat *st){memset(st,0,sizeof(*st));if(!strcmp(p,SF_ROOT)){st->mode=0040755;return 0;}if(!strcmp(p,SF_ROOT "/link")){st->mode=0120777;st->links=1;return 0;}if(!strcmp(p,SF_ROOT "/hard")){st->mode=0100644;st->links=2;return 0;}if(!strcmp(p,SF_ROOT "/sample.txt")&&disk_present){st->mode=0100644;st->links=1;st->size=disk_n;return 0;}vibe_errno=2;return -1;}
long vibe_open(const char *p,unsigned f){assert(f==VM_O_READ);struct vm_stat st;if(vibe_lstat(p,&st))return -1;if(!strcmp(p,SF_ROOT)){dir_pos=0;return 4;}assert(!strcmp(p,SF_ROOT "/sample.txt"));fd_pos=0;return 3;}
long vibe_close(unsigned f){assert(f==3||f==4);return 0;}
long vibe_read(unsigned f,void *p,size_t n){assert(f==3);if(n>disk_n-fd_pos)n=disk_n-fd_pos;memcpy(p,disk_bytes+fd_pos,n);fd_pos+=(unsigned)n;return (long)n;}
int64_t vibe_lseek(unsigned f,int64_t p,unsigned w){assert(f==3&&w==0);if(p<0||(uint64_t)p>disk_n)return -1;fd_pos=(unsigned)p;return p;}
long vibe_readdir(unsigned f,char *p,size_t n){assert(f==4&&n>=12);const char *v=dir_pos==0?"link":dir_pos==1?"hard":dir_pos==2&&disk_present?"sample.txt":0;dir_pos++;if(!v)return 0;strcpy(p,v);return (long)strlen(v);}
int vibe_fstat(unsigned f,struct vm_stat *st){return vibe_lstat(f==3?SF_ROOT "/sample.txt":SF_ROOT,st);}
int vibe_create(const char *p,const void *b,size_t n){assert(!strcmp(p,SF_ROOT "/sample.txt")&&n<=MAX_FILE);if(disk_present){vibe_errno=17;return -1;}disk_present=1;disk_n=(unsigned)n;memcpy(disk_bytes,b,n);creates++;return 0;}
static unsigned begin(uint8_t *p,unsigned type,unsigned id){p[0]=(uint8_t)type;put32(p+1,id);return 5;}
static unsigned request(uint8_t *p,unsigned type,unsigned id,const char *path){return begin(p,type,id)+addname(p+5,path);}
static const uint8_t *response(uint8_t *p,unsigned n,unsigned want){wire_n=0;assert(sf_packet(p,n));assert(wire_n>=19&&wire[5]==94&&wire[18]==want);unsigned len=get32(wire+10);assert(get32(wire+14)+4==len);return wire+19;}
static unsigned status(uint8_t *p,unsigned n){return get32(response(p,n,101)+4);}
static unsigned handle(uint8_t *p,unsigned type,unsigned id,unsigned token){unsigned n=begin(p,type,id);put32(p+n,4);put32(p+n+4,token);return n+8;}
int main(void){assert(selftest());peerwin=UINT32_MAX;peermax=8192;sock=1;uint8_t b[128];sftp_reset();outcrypt=0;/* fragmented init */b[0]=1;put32(b+1,3);uint8_t f[9];put32(f,5);memcpy(f+4,b,5);assert(sftp_feed(f,2)&&!wire_n);assert(sftp_feed(f+2,7)&&sf_version==3&&wire[18]==2);unsigned n=request(b,3,1,"/sample.txt");put32(b+n,26);put32(b+n+4,0);assert(status(b,n+8)==3);allow_upload=1;n=request(b,3,2,"/../ssh-hostseed");put32(b+n,1);put32(b+n+4,0);assert(status(b,n+8)!=0);n=request(b,3,3,"/link");put32(b+n,1);put32(b+n+4,0);assert(status(b,n+8)!=0);n=request(b,3,4,"/hard");put32(b+n,1);put32(b+n+4,0);assert(status(b,n+8)!=0);n=request(b,3,5,"/sample.txt");put32(b+n,26);put32(b+n+4,0);uint32_t token=get32(response(b,n+8,102)+8);assert(!disk_present);n=handle(b,6,6,token);put64(b+n,0);n+=8;n+=addstr(b+n,"hello",5);assert(!status(b,n)&&!disk_present);n=handle(b,4,7,token);assert(!status(b,n)&&disk_present&&creates==1&&disk_n==5);n=request(b,3,8,"sample.txt");put32(b+n,26);put32(b+n+4,0);assert(status(b,n+8)==3);n=request(b,3,9,"sample.txt");put32(b+n,1);put32(b+n+4,0);token=get32(response(b,n+8,102)+8);n=handle(b,5,10,token);put64(b+n,0);put32(b+n+8,5);const uint8_t *reply=response(b,n+12,103);assert(get32(reply+4)==5&&!memcmp(reply+8,"hello",5));n=handle(b,4,11,token);assert(!status(b,n));n=request(b,11,12,"/");token=get32(response(b,n,102)+8);n=handle(b,12,13,token);reply=response(b,n,104);assert(get32(reply+4)==1&&get32(reply+8)==10&&!memcmp(reply+12,"sample.txt",10));assert(status(b,n)==1);n=handle(b,4,14,token);assert(!status(b,n));disk_present=0;n=request(b,3,15,"sample.txt");put32(b+n,26);put32(b+n+4,0);token=get32(response(b,n+8,102)+8);n=handle(b,6,16,token);put64(b+n,0);n+=8;n+=addstr(b+n,"abort",5);assert(!status(b,n));sftp_reset();assert(!disk_present&&creates==1);puts("[SFTP] PASS fragmented init, read-only default, traversal/link refusal, create-only atomic upload, no overwrite, read/list, interrupted upload discard (host ABI mock)");return 0;}
