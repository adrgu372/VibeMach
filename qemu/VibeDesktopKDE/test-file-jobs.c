/* SPDX-License-Identifier: GPL-3.0-only
 * Run the transfer planner against actual EXT4 mutations on a private RAM image. */
#define main old_tx_main
#include "../native/services-qemu/tx-test.c"
#undef main
#include "metadata.h"
#include "file_jobs.h"
static struct vf_table fds;
static int st(const char *path,struct fj_stat *out){char resolved[VF_PATH];int rc=vf_resolve(&v,"/",path,0,0,resolved);if(rc)return rc;int n=vf_lookup(&v,resolved);if(n<0)return n;*out=(struct fj_stat){s.inode[n],v.node[n].size,v.node[n].type==VF_DIR?FJ_DIR:v.node[n].type==VF_REG?FJ_REG:0120000};return 0;}
static long op(const char *path){return vf_open(&v,&fds,path,VF_READ);}
static long nx(long fd,char *out,unsigned cap){struct vf_fd *d=vf_get(&fds,(unsigned)fd,VF_READ);if(!d)return -9;unsigned next;const char *name;int n=vf_next(&v,d,&next,&name);if(n<=0)return n;if((unsigned)n>=cap)return -36;memcpy(out,name,n);out[n]=0;d->pos=next;return n;}
static void cl(long fd){assert(!vf_close(&fds,(unsigned)fd));}
static int mk(const char *path){return md_operation(&t,&s,&v,&p,MD_MKDIR,path,0,0,0);}
static int cp(const char *a,const char *b){int n=vf_lookup(&v,a);if(n<0)return n;unsigned size=(unsigned)v.node[n].size;unsigned char *buf=malloc(size?size:1);assert(buf);int rc=storage_read(&s,n,0,buf,size);if(!rc)rc=md_operation(&t,&s,&v,&p,MD_COPY,a,b,buf,size);free(buf);return rc;}
static int mv(const char *a,const char *b){return md_operation(&t,&s,&v,&p,MD_RENAME,a,b,0,0);}
static const struct fj_io io={st,op,nx,cl,mk,cp,mv};
static int create(const char *path,const char *data){return md_operation(&t,&s,&v,&p,MD_CREATE,path,0,(const unsigned char *)data,strlen(data));}
int main(int argc,char **argv){
 assert(argc==2);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};assert(i.p&&i.stable);FILE *f=fopen(argv[1],"rb");assert(f&&fread(i.p,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.stable,i.p,SIZE);assert(!mount_image(&i));
 assert(!mk("/disk/srcdir")&&!mk("/disk/srcdir/sub")&&!mk("/disk/target"));
 assert(!create("/disk/srcdir/a","alpha")&&!create("/disk/srcdir/sub/b","beta"));
 struct fj_job j={0};assert(fj_add(&j,&io,"/disk/srcdir","/disk/srcdir/sub/new")==-22);assert(!j.count);
 assert(!fj_add(&j,&io,"/disk/srcdir","/disk/target/srcdir")&&!fj_expand(&j,&io));assert(j.count==4&&j.total==9);assert(vf_lookup(&v,"/disk/target/srcdir")<0);
 j.active=1;assert(!fj_step(&j,&io)&&j.active&&j.done==1);while(j.active)assert(!fj_step(&j,&io));assert(j.done==4&&j.bytes==9);
 assert(!mount_image(&i)&&!check_file("/disk/target/srcdir/a","alpha")&&!check_file("/disk/target/srcdir/sub/b","beta"));
 memset(&j,0,sizeof(j));assert(fj_add(&j,&io,"/disk/srcdir","/disk/target/srcdir")==-17);
 assert(!fj_add(&j,&io,"/disk/srcdir/a","/disk/target/a"));assert(!create("/disk/target/a","do not overwrite"));j.active=1;assert(fj_step(&j,&io)==-17&&!j.active&&!check_file("/disk/target/a","do not overwrite"));
 memset(&j,0,sizeof(j));assert(!fj_add(&j,&io,"/disk/srcdir/a","/disk/target/changed"));assert(!md_operation(&t,&s,&v,&p,MD_REPLACE,"/disk/srcdir/a",0,(const unsigned char *)"changed",7));j.active=1;assert(fj_step(&j,&io)==-116&&!j.active);
 assert(!md_operation(&t,&s,&v,&p,MD_SYMLINK,"/disk/link",0,(const unsigned char *)"/disk/srcdir",12));memset(&j,0,sizeof(j));assert(fj_add(&j,&io,"/disk/link","/disk/target/link")==-95);assert(fj_add(&j,&io,"/disk/link/a","/disk/target/unsafe")==-20);assert(fj_add(&j,&io,"/disk/srcdir/a","/disk/link/unsafe")==-20);
 assert(!mk("/disk/.Trash"));memset(&j,0,sizeof(j));j.move=1;assert(fj_add(&j,&io,"/disk/srcdir","/disk/.Trash/srcdir")==-21);assert(!fj_add(&j,&io,"/disk/srcdir/a","/disk/.Trash/a"));j.active=1;assert(!fj_step(&j,&io)&&!j.active);assert(!mount_image(&i)&&vf_lookup(&v,"/disk/srcdir/a")<0&&!check_file("/disk/.Trash/a","changed"));assert(!mv("/disk/.Trash/a","/disk/srcdir/a"));assert(!mount_image(&i)&&!check_file("/disk/srcdir/a","changed"));
 puts("[FILE JOBS] PASS recursive copy on EXT4, progress, remount, collision, self-copy, stale source, link refusal, Trash and restore");free(i.p);free(i.stable);return 0;
}
