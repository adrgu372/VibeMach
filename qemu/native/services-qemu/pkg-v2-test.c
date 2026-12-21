/* SPDX-License-Identifier: GPL-3.0-only */
#define _GNU_SOURCE
#define VPKG_HOST_TEST
#define main native_vibepkg_main
#include "apps/vibepkg.c"
#undef main
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <dirent.h>
int vibe_errno;
static int mutations, fail_create_at=-1;
static char sandbox[512];
static const char *hp(const char *p){static char a[1024];if(p[0]=='/'){assert(!strncmp(p,"/disk",5)&&(p[5]=='/'||!p[5]));assert(snprintf(a,sizeof(a),"%s%s",sandbox,p)<(int)sizeof(a));return a;}return p;}
static long vr(long r){if(r<0)vibe_errno=errno;return r;}
int vibe_printf(const char *f,...){va_list v;va_start(v,f);int rc=vprintf(f,v);va_end(v);return rc;}
int vibe_snprintf(char *p,size_t n,const char *f,...){va_list v;va_start(v,f);int rc=vsnprintf(p,n,f,v);va_end(v);return rc;}
long vibe_open(const char *p,unsigned f){return vr(open(hp(p),f==VM_O_READ?O_RDONLY:O_WRONLY|O_NOFOLLOW));}
int64_t vibe_lseek(unsigned f,int64_t p,unsigned w){return vr(lseek(f,p,w));}
long vibe_close(unsigned f){return vr(close(f));}
long vibe_read(unsigned f,void *b,size_t n){return vr(read(f,b,n>4096?4096:n));}
long vibe_write(unsigned f,const void *b,size_t n){return vr(write(f,b,n>4096?4096:n));}
int vibe_lstat(const char *p,struct vm_stat *st){struct stat s;if(lstat(hp(p),&s))return (int)vr(-1);*st=(struct vm_stat){.size=(uint64_t)s.st_size,.inode=s.st_ino,.mode=s.st_mode,.links=s.st_nlink};return 0;}
int vibe_mkdir(const char *p){int rc=mkdir(hp(p),0700);if(!rc)mutations++;return (int)vr(rc);}
int vibe_unlink(const char *p){int rc=unlink(hp(p));if(!rc)mutations++;return (int)vr(rc);}
int vibe_rmdir(const char *p){return (int)vr(rmdir(hp(p)));}
static int hostwrite(const char *p,const void *b,size_t n,int flags){int fd=open(hp(p),O_WRONLY|flags|O_NOFOLLOW,0600);if(fd<0)return (int)vr(-1);const uint8_t *q=b;while(n){ssize_t k=write(fd,q,n);if(k<=0){int e=errno;close(fd);errno=e;return (int)vr(-1);}q+=k;n-=(size_t)k;}assert(!close(fd));mutations++;return 0;}
int vibe_create(const char *p,const void *b,size_t n){assert(n<=P2_FILE_MAX);if(fail_create_at==0){vibe_errno=28;return -1;}if(fail_create_at>0)fail_create_at--;return hostwrite(p,b,n,O_CREAT|O_EXCL);}
int vibe_replace_file(const char *p,const void *b,size_t n){return hostwrite(p,b,n,O_TRUNC);}
void *vibe_map_any(size_t n){return calloc(1,n);}
int vibe_unmap(void *p,size_t n){(void)n;free(p);return 0;}
static long p2_call(unsigned n,uint64_t a,uint64_t b){if(n==51)return fsync((int)a)?-errno:0;if(n==57){char src[1024],dest[1024];snprintf(src,sizeof(src),"%s",hp((const char*)a));snprintf(dest,sizeof(dest),"%s",hp((const char*)b));if(link(src,dest))return -errno;assert(!unlink(src));return 0;}return -38;}
static uint8_t *readall(const char *path,size_t *n){FILE *f=fopen(path,"rb");assert(f);assert(!fseek(f,0,SEEK_END));long z=ftell(f);assert(z>=0);rewind(f);uint8_t *p=calloc(1,(size_t)z+1);assert(p&&fread(p,1,(size_t)z,f)==(size_t)z);fclose(f);*n=(size_t)z;return p;}
static void freepkg(struct package *p){if(p->payload)vibe_unmap(p->payload,p->mapped);memset(p,0,sizeof(*p));}
static void rehash(struct package_header *h,const uint8_t *p){struct pkg_sha256 x;pkg_sha_init(&x);pkg_sha_add(&x,h,offsetof(struct package_header,digest));pkg_sha_add(&x,p,h->payload_bytes);pkg_sha_finish(&x,h->digest);}
#ifndef VPKG3_TEST
int main(int argc,char **argv){assert(argc==3);char *work=realpath(argv[2],sandbox);assert(work);assert(!mkdir(hp("/disk"),0700));size_t elf_n;uint8_t *elf=readall(argv[1],&elf_n);assert(!chdir(hp("/disk")));assert(!vibe_create("lin",elf,elf_n));uint8_t *resource=malloc(230000);assert(resource);memset(resource,0x55,230000);assert(!vibe_create("data",resource,230000));assert(!vibe_create("data2",resource,100000));free(resource);
 char *build[]={"vpkg","build","lin","--version","1.0.0","--add","share/data=data","--add","lib/data2=data2",0};assert(!p2_build(9,build));size_t n;uint8_t *wire=readall("lin-1.0.0-arm64.vpkg",&n);assert(n>P2_FILE_MAX);assert(p2_build(9,build)==-17);size_t n2;uint8_t *again=readall("lin-1.0.0-arm64.vpkg",&n2);assert(n2==n&&!memcmp(wire,again,n));free(again);
 struct package p={0};assert(!load_package("lin-1.0.0-arm64.vpkg",&p,0));assert(p.header.format==2&&p.header.reserved==3);char ver[16],exe[64];fail_create_at=1;assert(p2_install(&p)==-28);fail_create_at=-1;assert(read_active("lin",ver)==-2);assert(p2_check_release("lin","1.0.0",exe,0)==-2);assert(!p2_install(&p));assert(!read_active("lin",ver)&&!strcmp(ver,"1.0.0"));assert(!p2_resolve("lin",ver,exe,1)&&!strcmp(exe,"/disk/apps/lin/1.0.0/main"));assert(!p2_install(&p));
 struct p2_entry *e=p.payload;strcpy(e[1].path,"share/../escape");assert(p2_validate(&p)==-74);freepkg(&p);assert(!load_package("lin-1.0.0-arm64.vpkg",&p,0));e=p.payload;strcpy(e[2].path,e[1].path);assert(p2_validate(&p)==-74);freepkg(&p);assert(!load_package("lin-1.0.0-arm64.vpkg",&p,0));e=p.payload;e[1].offset++;assert(p2_validate(&p)==-74);freepkg(&p);
 uint8_t seed[32]={9},sk[64],pk[32];crypto_ed25519_key_pair(sk,pk,seed);struct update_envelope envelope={.magic={'V','U','P','D'},.version=1};const char domain[]="VibeMach/VibeUpdate/v1";uint8_t msg[sizeof(domain)+32];memcpy(msg,domain,sizeof(domain));memcpy(msg+sizeof(domain),((struct package_header*)wire)->digest,32);crypto_ed25519_sign(envelope.signature,sk,msg,sizeof(msg));uint8_t *signed_wire=malloc(n+sizeof(envelope));assert(signed_wire);memcpy(signed_wire,&envelope,sizeof(envelope));memcpy(signed_wire+sizeof(envelope),wire,n);assert(!hostwrite("signed.vupd",signed_wire,n+sizeof(envelope),O_CREAT|O_EXCL));assert(!load_package("signed.vupd",&p,pk));freepkg(&p);signed_wire[8]^=1;assert(!hostwrite("bad.vupd",signed_wire,n+sizeof(envelope),O_CREAT|O_EXCL));assert(load_package("bad.vupd",&p,pk)==-129);freepkg(&p);free(signed_wire);crypto_wipe(sk,sizeof(sk));
 wire[n-1]^=1;assert(!hostwrite("bad.vpkg",wire,n,O_CREAT|O_EXCL));assert(load_package("bad.vpkg",&p,0)==-84);freepkg(&p);wire[n-1]^=1;
 /* Valid digest, invalid entry still rejected, with no filesystem mutations. */
 struct package_header *h=(void*)wire;e=(void*)(wire+sizeof(*h));memset(e[1].path,0,32);strcpy(e[1].path,"../escape");rehash(h,(uint8_t*)e);assert(!hostwrite("escape.vpkg",wire,n,O_CREAT|O_EXCL));assert(load_package("escape.vpkg",&p,0)==-74);freepkg(&p);free(wire);
 build[4]="2.0.0";assert(!p2_build(9,build));assert(!load_package("lin-2.0.0-arm64.vpkg",&p,0));assert(!install(&p));freepkg(&p);assert(!read_active("lin",ver)&&!strcmp(ver,"2.0.0"));assert(!activate("lin","1.0.0"));assert(!read_active("lin",ver)&&!strcmp(ver,"1.0.0"));assert(!p2_remove("lin"));assert(read_active("lin",ver)==-2);assert(!activate("lin","2.0.0"));
 assert(!vibe_replace_file("/disk/apps/lin/2.0.0/share/data","x",1));assert(p2_resolve("lin","2.0.0",exe,0)==-84);assert(activate("lin","2.0.0")==-84);assert(!activate("lin","1.0.0"));
 /* Legacy signed format remains readable and installable. */
 struct package_header old={.magic={'V','P','K','G'},.format=1,.payload_bytes=elf_n};strcpy(old.name,"legacy");strcpy(old.version,"1.0.0");rehash(&old,elf);uint8_t *v1=malloc(sizeof(old)+elf_n);memcpy(v1,&old,sizeof(old));memcpy(v1+sizeof(old),elf,elf_n);assert(!vibe_create("legacy.vpkg",v1,sizeof(old)+elf_n));free(v1);assert(!load_package("legacy.vpkg",&p,0));assert(!install(&p));freepkg(&p);assert(!p2_resolve("legacy","1.0.0",exe,0)&&!strcmp(exe,"/disk/apps/legacy/1.0.0"));free(elf);
 puts("[VPKG2] PASS build >256 KiB, multi-file install, interrupted staging retry, immutable release, digest, path/duplicate/offset refusal, signed local, rollback, removal, corrupted installed data, VPKG1 (host filesystem adapter)");return 0;}

#else
#include "pkg-v3-test.inc"
#endif
