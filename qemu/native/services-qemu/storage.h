#ifndef VM_STORAGE_H
#define VM_STORAGE_H
#include "vfs.h"
#include "ext4ro.h"
struct storage {struct blockcache cache;struct ex_fs fs;uint32_t inode[VF_NODES];unsigned mounted;};
static inline void storage_drop_view(struct storage *s, struct vf_fs *v) {
    for (unsigned i = 0; i < v->count; i++) {
        if (!s->inode[i]) continue;
        v->node[i] = (struct vf_node){0};
        s->inode[i] = 0;
    }
    while (v->count && !v->node[v->count-1].type) v->count--;
    s->mounted = 0;
}

/* Bounded mount-time directory discovery; regular file data stays on disk.
 * Supports fast symlinks; other special files remain outside this profile. */
static inline int storage_mount_partition(struct storage *s,struct vf_fs *v,struct partition p){
    if (s->mounted) return -16;
    int r=ex_mount(&s->fs,&s->cache,p);if(r)return r;
    int root=vf_add(v,"/disk",VF_DIR,0,0);if(root<0)return root;s->inode[root]=2;
    unsigned queue[VF_NODES], count=1;
    queue[0]=(unsigned)root;
    for(unsigned next=0;next<count;next++){
        unsigned i=queue[next];
        struct vf_node *n=&v->node[i];struct ex_inode d;
        if((r=ex_inode_get(&s->fs,s->inode[i],&d)))goto bad;if((d.mode&0xf000)!=0x4000){r=-22;goto bad;}
        uint32_t pos=0,ino;char name[256];while((r=ex_next(&s->fs,&d,&pos,&ino,name))>0){
            if(vf_eq(name,".")||vf_eq(name,".."))continue;
            struct ex_inode e;if((r=ex_inode_get(&s->fs,ino,&e)))goto bad;unsigned mode=e.mode&0xf000,type=mode==0x4000?VF_DIR:mode==0x8000?VF_REG:mode==0xa000?VF_LNK:0;
            if(!type){r=-95;goto bad;}if(type==VF_DIR)for(unsigned j=0;j<v->count;j++)if(v->node[j].type==VF_DIR&&s->inode[j]==ino){r=-22;goto bad;}
            char path[VF_PATH];unsigned k=0,j=0;while(n->path[k]){path[k]=n->path[k];k++;}path[k++]='/';while(name[j]&&k<VF_PATH-1)path[k++]=name[j++];if(name[j]){r=-36;goto bad;}path[k]=0;
            int idx=vf_add(v,path,type,0,type!=VF_DIR?e.size:0);if(idx<0){r=idx;goto bad;}s->inode[idx]=ino;
            if(type==VF_LNK){for(unsigned j=0;j<e.size;j++)v->node[idx].link[j]=(char)e.extent[j];v->node[idx].link[e.size]=0;}
            if(type==VF_DIR)queue[count++]=(unsigned)idx;
        }if(r<0)goto bad;
    }
    /* A regular inode may have several names, but its on-disk link count
     * must match the complete mounted namespace before we can unlink it. */
    for(unsigned i=0;i<v->count;i++)if(s->inode[i]&&(v->node[i].type==VF_REG||v->node[i].type==VF_LNK)){
        unsigned links=0;int first=1;
        for(unsigned j=0;j<v->count;j++)if(s->inode[j]==s->inode[i]){links++;if(j<i)first=0;}
        if(first){struct ex_inode e;if((r=ex_inode_get(&s->fs,s->inode[i],&e)))goto bad;if(e.links!=links){r=-22;goto bad;}}
    }
    s->mounted=1;return 0;
bad: storage_drop_view(s,v);return r;
}
static inline int storage_mount(struct storage *s,struct vf_fs *v){if(s->mounted)return -16;struct partition p;int r=block_partition(&s->cache,&p);return r?r:storage_mount_partition(s,v,p);}
static inline int storage_read(struct storage *s,unsigned idx,uint64_t off,void *buf,unsigned n){if(!s->mounted||idx>=VF_NODES||!s->inode[idx])return -5;struct ex_inode v;int r=ex_inode_get(&s->fs,s->inode[idx],&v);if(r)return r;if((v.mode&0xf000)!=0x8000)return -21;return ex_file_read(&s->fs,&v,off,buf,n);}
#endif
