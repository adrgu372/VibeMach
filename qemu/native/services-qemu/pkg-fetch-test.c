/* SPDX-License-Identifier: GPL-3.0-only */
#define main native_vibepkg_main
#include "apps/vibepkg.c"
#undef main
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
int vibe_errno;
static uint8_t public_key[32],wire[PF_MAX+PF_HEADER];static unsigned wire_n,wire_pos,key_pos,mutations,closes,request_n;
static char request[256];
static uint8_t *elf;static size_t elf_n;
int vibe_printf(const char *fmt,...){(void)fmt;return 0;}
int vibe_snprintf(char *p,size_t n,const char *fmt,...){va_list a;va_start(a,fmt);int rc=vsnprintf(p,n,fmt,a);va_end(a);return rc;}
int vibe_clock_get(unsigned c,struct vm_time *t){(void)c;*t=(struct vm_time){0};return 0;}
int vibe_nanosleep(uint64_t n){(void)n;return 0;}
long vibe_tcp_connect(uint32_t ip,unsigned port){assert(ip==VM_IPV4(10,0,2,2)&&port==40809);wire_pos=request_n=0;return 9;}
int vibe_tcp_status(long h){assert(h==9);return 1;}
long vibe_tcp_write(long h,const void *p,size_t n){assert(h==9&&n<sizeof(request)-request_n);if(n>5)n=5;memcpy(request+request_n,p,n);request_n+=(unsigned)n;request[request_n]=0;return (long)n;}
long vibe_tcp_read(long h,void *p,size_t n){assert(h==9&&strstr(request,"GET /hello-1.0.0.vupd HTTP/1.0\r\n"));if(n>17)n=17;if(n>wire_n-wire_pos)n=wire_n-wire_pos;memcpy(p,wire+wire_pos,n);wire_pos+=(unsigned)n;return (long)n;}
int vibe_tcp_close(long h){assert(h==9);closes++;return 0;}
long vibe_open(const char *p,unsigned f){assert(!strcmp(p,"/disk/pkg-key.pub")&&f==VM_O_READ);key_pos=0;return 3;}
long vibe_read(unsigned f,void *p,size_t n){assert(f==3);if(n>32-key_pos)n=32-key_pos;memcpy(p,public_key+key_pos,n);key_pos+=(unsigned)n;return (long)n;}
long vibe_close(unsigned f){assert(f==3);return 0;}
void *vibe_map_any(size_t n){assert(n<=VM_ANON_PAGES*VM_ANON_PAGE_BYTES);return calloc(1,n);}
int vibe_unmap(void *p,size_t n){(void)n;free(p);return 0;}
int vibe_lstat(const char *p,struct vm_stat *st){(void)p;(void)st;vibe_errno=2;return -1;}
int vibe_mkdir(const char *p){assert(!strcmp(p,"/disk/apps")||!strcmp(p,"/disk/apps/hello"));mutations++;return 0;}
int vibe_create(const char *p,const void *b,size_t n){if(!strcmp(p,"/disk/apps/hello/1.0.0")){assert(n==elf_n&&!memcmp(b,elf,n));}else{assert(!strcmp(p,"/disk/apps/hello/active")&&n==5&&!memcmp(b,"1.0.0",5));}mutations++;return 0;}
int vibe_replace_file(const char *p,const void *b,size_t n){(void)p;(void)b;(void)n;assert(0);return -1;}
static void build(const uint8_t *sk,int bad,const char *name){struct package_header h={.magic={'V','P','K','G'},.format=1,.payload_bytes=(uint32_t)elf_n};strcpy(h.name,name);strcpy(h.version,"1.0.0");struct pkg_sha256 hash;pkg_sha_init(&hash);pkg_sha_add(&hash,&h,offsetof(struct package_header,digest));pkg_sha_add(&hash,elf,elf_n);pkg_sha_finish(&hash,h.digest);struct update_envelope e={.magic={'V','U','P','D'},.version=1};static const char domain[]="VibeMach/VibeUpdate/v1";uint8_t message[sizeof(domain)+32];memcpy(message,domain,sizeof(domain));memcpy(message+sizeof(domain),h.digest,32);crypto_ed25519_sign(e.signature,sk,message,sizeof(message));if(bad)e.signature[0]^=1;unsigned len=(unsigned)(sizeof(h)+sizeof(e)+elf_n);int k=snprintf((char*)wire,PF_HEADER,"HTTP/1.0 200 OK\r\nContent-Type: application/octet-stream\r\nContent-Length: %u\r\n\r\n",len);assert(k>0);memcpy(wire+k,&e,sizeof(e));memcpy(wire+k+sizeof(e),&h,sizeof(h));memcpy(wire+k+sizeof(e)+sizeof(h),elf,elf_n);wire_n=(unsigned)k+len;}
int main(int argc,char **argv){assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);elf=malloc(PF_MAX);assert(elf);elf_n=fread(elf,1,PF_MAX,f);assert(feof(f));fclose(f);assert(elf_n+168<PF_MAX);uint8_t seed[32]={1},sk[64];crypto_ed25519_key_pair(sk,public_key,seed);build(sk,0,"hello");assert(!fetch_install("10.0.2.2","40809","hello","1.0.0")&&mutations==4&&closes==1);mutations=0;build(sk,1,"hello");assert(fetch_install("10.0.2.2","40809","hello","1.0.0")==-129&&!mutations);build(sk,0,"other");assert(fetch_install("10.0.2.2","40809","hello","1.0.0")==-74&&!mutations);build(sk,0,"hello");wire_n--;assert(fetch_install("10.0.2.2","40809","hello","1.0.0")==-74&&!mutations);build(sk,0,"hello");wire[wire_n++]=1;assert(fetch_install("10.0.2.2","40809","hello","1.0.0")==-74&&!mutations);unsigned size;const char *bad[]={"HTTP/1.0 302 Found\r\nContent-Length: 300\r\n\r\n","HTTP/1.0 200 OK\r\nContent-Length: 300\r\nContent-Length: 300\r\n\r\n","HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 300\r\n\r\n","HTTP/1.0 200 OK\r\nContent-Length: 999999\r\n\r\n"};for(unsigned i=0;i<sizeof(bad)/sizeof(*bad);i++)assert(pf_header(bad[i],(unsigned)strlen(bad[i]),&size));crypto_wipe(sk,sizeof(sk));free(elf);puts("[PKG FETCH] PASS fragmented binary HTTP, Ed25519 trust and ELF verification, bad signature/name/truncated/extra/redirect/duplicate/chunked/oversize refusal before any mutation (host ABI mock)");return 0;}
