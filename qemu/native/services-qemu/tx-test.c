#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "tx.h"
#define SIZE (16u*1024u*1024u)
struct image {unsigned char *p,*stable;unsigned ops,cut,flushes;int immediate;};
static int rd(void *ctx,uint64_t lba,unsigned char *p){struct image *i=ctx;if(lba>=SIZE/512)return -5;memcpy(p,i->p+lba*512,512);return 0;}
static int wr(void *ctx,uint64_t lba,const unsigned char *p){struct image *i=ctx;if(++i->ops==i->cut||lba>=SIZE/512)return -5;memcpy(i->p+lba*512,p,512);if(i->immediate)memcpy(i->stable+lba*512,p,512);return 0;}
static int fl(void *ctx){struct image *i=ctx;if(++i->ops==i->cut)return -5;memcpy(i->stable,i->p,SIZE);i->flushes++;return 0;}
static struct storage s;static struct vf_fs v;static struct persist p;static struct transaction t;
static int mount_image(struct image *i){memset(&s,0,sizeof(s));memset(&v,0,sizeof(v));memset(&t,0,sizeof(t));s.cache.dev=(struct blockdev){.sectors=SIZE/512,.read_sector=rd,.ctx=i,.write_sector=wr,.flush=fl};assert(vf_add(&v,"/",VF_DIR,0,0)>=0);int r=storage_mount(&s,&v);if(r)return r;r=persist_enable(&p,&s,&v);if(r)return r;return tx_enable(&t,&s,&p);}
static void save(const char *dir,const char *name,const unsigned char *data){char path[512];assert(snprintf(path,sizeof(path),"%s/%s",dir,name)>0);FILE *f=fopen(path,"wb");assert(f&&fwrite(data,1,SIZE,f)==SIZE&&!fclose(f));}
/* Independent narrow decoder for our journal profile, for the crash model.
 * Does not call tx_commit or the guest filesystem implementation. */
static unsigned decode(unsigned char *d,unsigned journal){unsigned char *js=d+journal*4096;uint32_t start=tx_be32(js+28),seq=tx_be32(js+24);if(!start){d[1120]&=(unsigned char)~4u;return 0;}
 unsigned char *desc=js+start*4096;assert(tx_be32(desc)==JMAGIC&&tx_be32(desc+4)==1&&tx_be32(desc+8)==seq);unsigned at=12,n=0,flags[TX_MAX],dest[TX_MAX];do{assert(n<TX_MAX);dest[n]=tx_be32(desc+at);flags[n]=tx_be32(desc+at+4);assert(dest[n]<4096&&(dest[n]<journal||dest[n]>=journal+tx_be32(js+16)));at+=8;if(!(flags[n]&2)){assert(!memcmp(desc+at,js+48,16));at+=16;}n++;}while(!(flags[n-1]&8));
 unsigned char *commit=desc+(n+1)*4096;unsigned committed=tx_be32(commit)==JMAGIC&&tx_be32(commit+4)==2&&tx_be32(commit+8)==seq;
 if(committed)for(unsigned k=0;k<n;k++){memcpy(d+dest[k]*4096,desc+(k+1)*4096,4096);if(flags[k]&1)tx_putbe(d+dest[k]*4096,JMAGIC);}
 tx_putbe(js+28,0);tx_putbe(js+24,seq+1);d[1120]&=(unsigned char)~4u;return committed?2:1;
}
static int check_file(const char *name,const char *text){int idx=vf_lookup(&v,name);if(idx<0)return idx;unsigned n=strlen(text);unsigned char out[128];assert(v.node[idx].size==n);assert(!storage_read(&s,idx,0,out,n)&&!memcmp(out,text,n));return 0;}
int main(int argc,char **argv){assert(argc==3);unsigned char *original=malloc(SIZE),*final=malloc(SIZE);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};assert(original&&final&&i.p&&i.stable);FILE *f=fopen(argv[1],"rb");assert(f&&fread(original,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.p,original,SIZE);memcpy(i.stable,original,SIZE);int rc=mount_image(&i);if(rc)fprintf(stderr,"tx mount=%d\n",rc);assert(!rc);unsigned j=t.journal,jlen=t.jlen;const char *name="/disk/new.txt",*text="transaction OK\n";
 assert(tx_create(&t,&s,&v,&p,"/disk/hello.txt",(const unsigned char*)text,strlen(text))==-17);assert(tx_create(&t,&s,&v,&p,"/disk/bin/new",(const unsigned char*)text,strlen(text))==-95);assert(!i.ops);
 assert(!tx_create(&t,&s,&v,&p,name,(const unsigned char*)text,strlen(text)));unsigned ops=i.ops;assert(t.commits==1&&!check_file(name,text));memcpy(final,i.stable,SIZE);assert(!mount_image(&i)&&!check_file(name,text));
 assert(!tx_create(&t,&s,&v,&p,"/disk/empty",(const unsigned char*)"",0));assert(!tx_create(&t,&s,&v,&p,"/disk/second",(const unsigned char*)"abc",3));assert(!mount_image(&i)&&!check_file("/disk/empty","")&&!check_file("/disk/second","abc"));save(argv[2],"tx-clean.ext4",i.p);
 unsigned before=0,after=0,prelog=0,postlog=0,partial=0;for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
   memcpy(i.p,original,SIZE);memcpy(i.stable,original,SIZE);i.ops=i.flushes=0;i.cut=cut;i.immediate=mode;assert(!mount_image(&i));assert(tx_create(&t,&s,&v,&p,name,(const unsigned char*)text,strlen(text))==-5);assert(t.failed&&p.failed&&!t.enabled&&!p.enabled);unsigned prior=i.ops;assert(tx_create(&t,&s,&v,&p,name,(const unsigned char*)text,strlen(text))==-5&&i.ops==prior);
   memcpy(i.p,i.stable,SIZE);i.cut=0;unsigned dirty=!!(i.p[1120]&4);if(dirty)assert(mount_image(&i)<0);
   unsigned char *js=i.p+j*4096;unsigned start=tx_be32(js+28);unsigned state=0;
   if(start){unsigned char *desc=js+start*4096;unsigned committed=tx_be32(desc+8)==tx_be32(desc+8+8*4096)&&tx_be32(desc+8*4096)==JMAGIC&&tx_be32(desc+8*4096+4)==2; /* 7 images */
       if(!committed&&!prelog){save(argv[2],"tx-crash-uncommitted.ext4",i.p);prelog=1;}
       if(committed&&!postlog){save(argv[2],"tx-crash-committed.ext4",i.p);postlog=1;}
       if(committed&&!partial&&memcmp(i.p+4096,original+4096,4096)){save(argv[2],"tx-crash-checkpoint.ext4",i.p);partial=1;}}
   if(dirty)state=decode(i.p,j);assert(!mount_image(&i));int exists=check_file(name,text)==0;const unsigned char *expected=exists?final:original;
   assert(!memcmp(i.p,expected,j*4096));assert(!memcmp(i.p+(j+jlen)*4096,expected+(j+jlen)*4096,SIZE-(j+jlen)*4096));if(exists)after++;else before++;if(state==2)assert(exists);if(state==1)assert(!exists);
 }
 assert(prelog&&postlog&&partial&&before&&after);printf("[HOST] PASS JBD2 create empty/data, remount, allocation audit, duplicate/path refusal; %u crash cuts (%u old, %u new), two persistence models, dirty mount refusal, write fencing\n",ops*2,before,after);free(original);free(final);free(i.p);free(i.stable);return 0;}
