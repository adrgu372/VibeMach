#ifndef VM_GROUP_LAYOUT_H
#define VM_GROUP_LAYOUT_H
#include "ext4ro.h"
/* Bounded, non-flex_bg, 32-bit EXT4 geometry. Variable-length primary GDT;
 * backup superblocks/GDTs are reserved, never targets of journal writes. */
struct rw_group {uint32_t start,end,bmap,imap,table,nt;unsigned backup;};
static inline int rw_power(unsigned n,unsigned p){if(!n)return 0;while(n%p==0)n/=p;return n==1;}
static inline int rw_backup(unsigned sparse,unsigned g){return !sparse||g==0||rw_power(g,3)||rw_power(g,5)||rw_power(g,7);}
static inline int rw_geometry(const struct ex_fs *f){
    return f->bs==4096&&!f->first&&f->groups&&f->gdt_blocks&&f->ipg&&f->ipg<=f->bs*8&&!(f->ipg%16)&&f->isize==256&&f->inodes==(uint64_t)f->groups*f->ipg;
}
static inline int rw_profile(const struct ex_fs *f,const unsigned char *sb,unsigned recovery){
    return rw_geometry(f)&&le32(sb+92)==4&&le32(sb+96)==(recovery?0x46u:0x42u)&&!(le32(sb+100)&~3u)&&!le16(sb+206)&&le32(sb+224)==8&&le32(sb+84)==11&&le16(sb+348)<=32&&le16(sb+350)<=32;
}
static inline int rw_contains(uint32_t start,uint32_t len,uint32_t b){return b>=start&&b-start<len;}
static inline int rw_group_get(const struct ex_fs *f,unsigned sparse,unsigned g,const unsigned char *gd,struct rw_group *out){
    if(g>=f->groups)return -22;
    struct rw_group a={.start=(uint32_t)((uint64_t)g*f->bpg),.end=(uint32_t)(((uint64_t)(g+1)*f->bpg>f->blocks)?f->blocks:(uint64_t)(g+1)*f->bpg),.bmap=le32(gd),.imap=le32(gd+4),.table=le32(gd+8),.nt=f->ipg/16,.backup=rw_backup(sparse,g)?1+f->gdt_blocks:0};
    if(a.end>f->blocks)a.end=f->blocks;
    if(a.backup>=a.end-a.start)return -22;
    unsigned first=a.start+a.backup;
    if(first>=a.end||!a.nt||le16(gd+28)||(le16(gd+18)&~4u)||a.bmap<first||a.imap<first||a.table<first||a.bmap>=a.end||a.imap>=a.end||a.table>=a.end||a.nt>a.end-a.table||a.bmap==a.imap||rw_contains(a.table,a.nt,a.bmap)||rw_contains(a.table,a.nt,a.imap))return -22;
    *out=a;return 0;
}
static inline int rw_group_read(struct ex_fs *f,unsigned sparse,unsigned g,struct rw_group *a){unsigned char gd[32];if(ex_read(f,4096+(uint64_t)g*32,gd,32))return -5;return rw_group_get(f,sparse,g,gd,a);}
static inline int rw_metadata(const struct rw_group *a,uint32_t b){return b==a->bmap||b==a->imap||rw_contains(a->table,a->nt,b)||(a->backup&&rw_contains(a->start,a->backup,b));}
#endif
