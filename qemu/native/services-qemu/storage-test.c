#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "storage.h"
#include "native_elf.h"
struct image {unsigned char *p;size_t n;};
static int rd(void *ctx,uint64_t lba,unsigned char *p){struct image *i=ctx;if(lba>=i->n/512)return -5;memcpy(p,i->p+lba*512,512);return 0;}
static struct storage s;
static struct vf_fs v;
static void reset(struct image *i){memset(&s,0,sizeof(s));memset(&v,0,sizeof(v));s.cache.dev=(struct blockdev){.sectors=i->n/512,.read_sector=rd,.ctx=i};assert(vf_add(&v,"/",VF_DIR,0,0)>=0);}
static void put32(unsigned char *p,uint32_t x){for(unsigned j=0;j<4;j++)p[j]=x>>(8*j);}
static void put64(unsigned char *p,uint64_t x){for(unsigned j=0;j<8;j++)p[j]=x>>(8*j);}
static void test_disk(struct image *i,unsigned kind){reset(i);int rc=storage_mount(&s,&v);if(rc)fprintf(stderr,"mount rc=%d kind=%u\n",rc,kind);assert(rc==0);assert(s.fs.part.kind==kind);int f=vf_lookup(&v,"/disk/hello.txt");assert(f>=0);unsigned char b[13000];assert(storage_read(&s,f,0,b,v.node[f].size)==0);assert(v.node[f].size==25&&!memcmp(b,"VibeMach EXT4 storage OK\n",25));
 f=vf_lookup(&v,"/disk/pattern.bin");assert(f>=0&&v.node[f].size==12345);assert(storage_read(&s,f,333,b,12000)==0);for(unsigned j=0;j<12000;j++)assert(b[j]==(333+j)%251);assert(storage_read(&s,f,12344,b,2)<0);
 f=vf_lookup(&v,"/disk/bin/hello");assert(f>=0&&v.node[f].size<sizeof(b));assert(storage_read(&s,f,0,b,v.node[f].size)==0);uint8_t perms[NM_PAGES];uint64_t entry;assert(!nm_elf_plan(b,v.node[f].size,perms,&entry));
 struct vf_table t={0};assert(vf_open(&v,&t,"/disk/hello.txt",VF_WRITE)==-30);assert(vf_open(&v,&t,"/disk",VF_READ)==0);assert(s.cache.hits&&s.cache.misses);}
int main(int argc,char **argv){assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);size_t n=ftell(f);rewind(f);struct image raw={malloc(n),n};assert(raw.p&&fread(raw.p,1,n,f)==n);fclose(f);test_disk(&raw,0);
 /* Verify an invalid extent and an invalid directory entry are rejected. */
 int fi=vf_lookup(&v,"/disk/pattern.bin");struct ex_inode x;assert(ex_inode_get(&s.fs,s.inode[fi],&x)==0);uint64_t block;
 assert(ex_map(&s.fs,&x,0,&block)==0&&block);x.extent[0]=0;assert(ex_map(&s.fs,&x,0,&block)<0);
 struct ex_inode root;assert(ex_inode_get(&s.fs,2,&root)==0&&ex_map(&s.fs,&root,0,&block)==0&&block);
 unsigned char *rec=raw.p+block*s.fs.bs;unsigned char save0=rec[4],save1=rec[5];rec[4]=rec[5]=0;reset(&raw);assert(storage_mount(&s,&v)<0&&v.count==1);rec[4]=save0;rec[5]=save1;
 struct image m={calloc(1,n+1024*1024),n+1024*1024};assert(m.p);memcpy(m.p+1024*1024,raw.p,n);m.p[510]=0x55;m.p[511]=0xaa;m.p[450]=0x83;put32(m.p+454,2048);put32(m.p+458,n/512);test_disk(&m,1);free(m.p);
 struct image g={calloc(1,n+2*1024*1024),n+2*1024*1024};assert(g.p);memcpy(g.p+1024*1024,raw.p,n);g.p[510]=0x55;g.p[511]=0xaa;g.p[450]=0xee;put32(g.p+454,1);put32(g.p+458,g.n/512-1);unsigned char *h=g.p+512,*e=g.p+1024;memcpy(h,"EFI PART",8);put32(h+8,0x10000);put32(h+12,92);put64(h+24,1);put64(h+32,g.n/512-1);put64(h+40,34);put64(h+48,g.n/512-34);put64(h+72,2);put32(h+80,128);put32(h+84,128);const unsigned char guid[]={0xaf,0x3d,0xc6,0x0f,0x83,0x84,0x72,0x47,0x8e,0x79,0x3d,0x69,0xd8,0x47,0x7d,0xe4};memcpy(e,guid,16);put64(e+32,2048);put64(e+40,2048+n/512-1);put32(h+88,~crc32_bytes(~0u,e,128*128));put32(h+16,~crc32_bytes(~0u,h,92));test_disk(&g,2);e[10]^=1;reset(&g);assert(storage_mount(&s,&v)<0&&v.count==1);free(g.p);
 unsigned char *sb=raw.p+1024;sb[96]|=4;reset(&raw);assert(storage_mount(&s,&v)<0&&v.count==1);sb[96]&=~4;sb[100]|=0x40;reset(&raw);assert(storage_mount(&s,&v)<0);sb[100]&=~0x40;raw.n=4096;reset(&raw);assert(storage_mount(&s,&v)<0);free(raw.p);puts("[HOST] PASS EXT4 raw/MBR/GPT, cross-block reads, disk ELF, cache, read-only, bad CRC, extent and dir corruption, recovery/unsupported flags, truncated disk");return 0;}
