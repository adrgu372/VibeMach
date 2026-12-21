/* SPDX-License-Identifier: GPL-3.0-only
 * Bounded, no-overwrite file transfer planner. Filesystem callbacks are shared
 * by the native UI and host tests. One mutation per step; never follows links.
 * Completed entries remain if a later entry fails. No implicit recursive delete.
 */
#ifndef VIBE_FILE_JOBS_H
#define VIBE_FILE_JOBS_H
#include <stdint.h>
#include <stddef.h>
#define FJ_MAX 64u
#define FJ_PATH 64u
#define FJ_DIR 0040000u
#define FJ_REG 0100000u
#define FJ_TYPE 0170000u
struct fj_stat {uint64_t inode,size;unsigned mode;};
struct fj_io {
 int (*stat)(const char *,struct fj_stat *);
 long (*open)(const char *);
 long (*next)(long,char *,unsigned);
 void (*close)(long);
 int (*mkdir)(const char *);
 int (*copy)(const char *,const char *);
 int (*move)(const char *,const char *);
};
struct fj_entry {char src[FJ_PATH],dst[FJ_PATH];struct fj_stat info;};
struct fj_job {struct fj_entry entries[FJ_MAX];unsigned count,done,active,move;int error;uint64_t bytes,total;};
static unsigned fj_len(const char *s){unsigned n=0;while(s[n])n++;return n;}
static int fj_eq(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static int fj_under(const char *root,const char *p){unsigned i=0;while(root[i]&&root[i]==p[i])i++;return !root[i]&&(!p[i]||p[i]=='/');}
static int fj_join(char out[FJ_PATH],const char *p,const char *name){unsigned n=fj_len(p),m=fj_len(name);if(!n||!m||n+m+(n>1)>=FJ_PATH)return -36;for(unsigned i=0;i<m;i++)if(name[i]=='/')return -22;if(fj_eq(name,".")||fj_eq(name,".."))return -22;for(unsigned i=0;i<n;i++)out[i]=p[i];if(n>1)out[n++]='/';for(unsigned i=0;i<=m;i++)out[n+i]=name[i];return 0;}
static int fj_canonical(const char *p){if(*p!='/')return 0;for(unsigned i=1;p[i];){unsigned s=i;while(p[i]&&p[i]!='/')i++;unsigned n=i-s;if(!n||(n==1&&p[s]=='.')||(n==2&&p[s]=='.'&&p[s+1]=='.'))return 0;if(p[i]&&!p[++i])return 0;}return fj_len(p)<FJ_PATH;}
/* Refuse symlinked ancestors, including a symlink introduced between plan and
 * execution. Missing destination ancestors are allowed only while planning. */
static int fj_parents(const struct fj_io *io,const char *path,int missing){
 char parent[FJ_PATH];struct fj_stat st;
 if(!fj_canonical(path)||!fj_under("/disk",path))return -22;
 for(unsigned i=1;path[i];i++)if(path[i]=='/'){
  for(unsigned j=0;j<i;j++){parent[j]=path[j];}parent[i]=0;
  int rc=io->stat(parent,&st);if(rc==-2&&missing)continue;if(rc)return rc;
  if((st.mode&FJ_TYPE)!=FJ_DIR)return -20;
 }
 return 0;
}
static int fj_add(struct fj_job *j,const struct fj_io *io,const char *src,const char *dst){if(j->count==FJ_MAX)return -28;if(!fj_canonical(src)||!fj_canonical(dst)||!fj_under("/disk",src)||!fj_under("/disk",dst)||fj_under(src,dst))return -22;struct fj_entry *e=&j->entries[j->count];int rc=fj_parents(io,src,0);if(!rc)rc=fj_parents(io,dst,1);if(!rc)rc=io->stat(src,&e->info);if(rc)return rc;unsigned kind=e->info.mode&FJ_TYPE;if(kind!=FJ_REG&&kind!=FJ_DIR)return -95;if(j->move&&kind==FJ_DIR)return -21;struct fj_stat st;rc=io->stat(dst,&st);if(rc!=-2)return rc?rc:-17;for(unsigned i=0;i<j->count;i++)if(fj_eq(j->entries[i].dst,dst))return -17;for(unsigned i=0;i<=fj_len(src);i++)e->src[i]=src[i];for(unsigned i=0;i<=fj_len(dst);i++)e->dst[i]=dst[i];if(kind==FJ_REG){if(UINT64_MAX-j->total<e->info.size)return -27;j->total+=e->info.size;}j->count++;return 0;}
static int fj_expand(struct fj_job *j,const struct fj_io *io){for(unsigned i=0;i<j->count;i++){struct fj_entry *e=&j->entries[i];if((e->info.mode&FJ_TYPE)!=FJ_DIR)continue;long fd=io->open(e->src);if(fd<0)return (int)fd;int rc=0;char name[FJ_PATH],src[FJ_PATH],dst[FJ_PATH];long n;while((n=io->next(fd,name,sizeof(name)))>0){if(n>=FJ_PATH){rc=-36;break;}name[n]=0;if(fj_eq(name,".")||fj_eq(name,".."))continue;if((rc=fj_join(src,e->src,name))||(rc=fj_join(dst,e->dst,name))||(rc=fj_add(j,io,src,dst)))break;}if(!rc&&n<0)rc=(int)n;io->close(fd);if(rc)return rc;}return 0;}
static int fj_step(struct fj_job *j,const struct fj_io *io){if(!j->active||j->done>=j->count)return 0;struct fj_entry *e=&j->entries[j->done];struct fj_stat st;int rc=fj_parents(io,e->src,0);if(!rc)rc=fj_parents(io,e->dst,0);if(!rc)rc=io->stat(e->src,&st);if(!rc&&(st.inode!=e->info.inode||st.size!=e->info.size||(st.mode&FJ_TYPE)!=(e->info.mode&FJ_TYPE)))rc=-116;if(!rc){int exists=io->stat(e->dst,&st);if(exists!=-2)rc=exists?exists:-17;}if(!rc)rc=(e->info.mode&FJ_TYPE)==FJ_DIR?io->mkdir(e->dst):j->move?io->move(e->src,e->dst):io->copy(e->src,e->dst);if(rc){j->error=rc;j->active=0;return rc;}if((e->info.mode&FJ_TYPE)==FJ_REG)j->bytes+=e->info.size;j->done++;if(j->done==j->count)j->active=0;return 0;}
#endif
