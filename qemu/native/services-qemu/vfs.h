#ifndef VM_VFS_H
#define VM_VFS_H
#include <stdint.h>
#include <stddef.h>
#include "abi/file_calls.h"
#define VF_NODES 1024
#define VF_PATH 64
#include "abi/posix_calls.h"
#define VF_FDS VM_FD_MAX
#define VF_REG 1
#define VF_DIR 2
#define VF_CON 3
#define VF_NULL 4
#define VF_LNK 5
#define VF_SYMLINK_MAX 59
#define VF_LINK_HOPS 16
#define VF_READ VM_O_READ
#define VF_WRITE VM_O_WRITE
#define VF_APPEND VM_O_APPEND
struct vf_node { char path[VF_PATH]; const unsigned char *data; uint64_t size; unsigned type; char link[VF_PATH]; };
struct vf_fs { struct vf_node node[VF_NODES]; unsigned count; };
struct vf_fd { unsigned node,flags; uint64_t pos; }; /* node is index+1 */
struct vf_table { struct vf_fd fd[VF_FDS]; };
static inline int vf_eq(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static inline int vf_lookup(const struct vf_fs *fs,const char *path){for(unsigned i=0;i<fs->count;i++)if(fs->node[i].type&&vf_eq(fs->node[i].path,path))return (int)i;return -2;}
static inline int vf_name_char(char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c=='+';}
static inline int vf_path_ok(const char *s){if(*s!='/')return 0;unsigned n=1,k=0;for(;s[n];n++){if(n>=VF_PATH)return 0;char c=s[n];if(c=='/'){if(!k||(k==1&&s[n-1]=='.')||(k==2&&s[n-1]=='.'&&s[n-2]=='.'))return 0;k=0;}else{if(!vf_name_char(c))return 0;k++;}}return n==1||(k&&!(k==1&&s[n-1]=='.')&&!(k==2&&s[n-1]=='.'&&s[n-2]=='.'));}
static inline int vf_add(struct vf_fs *fs,const char *path,unsigned type,const unsigned char *data,uint64_t size){if(!vf_path_ok(path)||vf_lookup(fs,path)>=0)return -22;unsigned n=0;while(n<fs->count&&fs->node[n].type)n++;if(n==VF_NODES)return -28;struct vf_node *v=&fs->node[n];unsigned k=0;do{v->path[k]=path[k];}while(path[k++]);v->type=type;v->data=data;v->size=size;v->link[0]=0;if(n==fs->count)fs->count++;return (int)n;}
static inline unsigned vf_len(const char *s){unsigned n=0;while(s[n])n++;return n;}
static inline void vf_copy(char *d,const char *s){while((*d++=*s++));}
static inline void vf_pop(char *p){unsigned n=vf_len(p);while(n>1&&p[n-1]!='/')n--;p[n>1?n-1:1]=0;}
/* Resolve each component before interpreting '..': a symlink can change
 * the containing directory. The final leaf can be missing only for create.
 * Link bytes are interpreted in the system namespace, not the disk root. */
static inline int vf_resolve(const struct vf_fs *fs,const char *cwd,const char *input,unsigned follow,unsigned missing,char out[VF_PATH]){
    char pending[2*VF_PATH],target[2*VF_PATH];unsigned len=vf_len(input),hops=0;
    if(!len)return -2;if(len>=VF_PATH)return -36;
    vf_copy(out,input[0]=='/'?"/":cwd);vf_copy(pending,input);unsigned pos=0;
    while(1){
        while(pending[pos]=='/')pos++;
        if(!pending[pos]){int i=vf_lookup(fs,out);return i<0?i:0;}
        int dir=vf_lookup(fs,out);if(dir<0)return dir;if(fs->node[dir].type!=VF_DIR)return -20;
        unsigned start=pos;while(pending[pos]&&pending[pos]!='/'){if(!vf_name_char(pending[pos]))return -22;pos++;}
        unsigned n=pos-start,rest=pos;while(pending[rest]=='/')rest++;
        unsigned final=!pending[rest],slash=pending[pos]=='/';
        if(n==1&&pending[start]=='.')continue;
        if(n==2&&pending[start]=='.'&&pending[start+1]=='.'){vf_pop(out);continue;}
        unsigned at=vf_len(out);if(at+(at>1)+n>=VF_PATH)return -36;
        if(at>1)out[at++]='/';for(unsigned j=0;j<n;j++)out[at+j]=pending[start+j];out[at+n]=0;
        int idx=vf_lookup(fs,out);
        if(idx<0)return final&&missing&&!slash?0:idx;
        if(fs->node[idx].type==VF_LNK&&(!final||follow||slash)){
            if(++hops>VF_LINK_HOPS)return -40;
            const char *link=fs->node[idx].link;unsigned l=vf_len(link),tail=vf_len(pending+pos);
            if(!l)return -2;if(l+tail>=sizeof(target))return -36;
            vf_copy(target,link);vf_copy(target+l,pending+pos);
            if(link[0]=='/')vf_copy(out,"/");else vf_pop(out);
            vf_copy(pending,target);pos=0;continue;
        }
        if(slash&&fs->node[idx].type!=VF_DIR)return -20;
        if(final)return 0;
    }
}
static inline int vf_open_mode(const struct vf_fs *fs,struct vf_table *t,const char *path,unsigned flags,int writable_node){if(!flags||(flags&~7u)||((flags&VF_APPEND)&&!(flags&VF_WRITE)))return -22;int i=vf_lookup(fs,path);if(i<0)return i;unsigned type=fs->node[i].type;if(type==VF_LNK)return -40;if((flags&VF_APPEND)&&type!=VF_REG)return -22;if((flags&VF_WRITE)&&(type==VF_DIR||(type==VF_REG&&i!=writable_node)))return -30;for(unsigned f=0;f<VF_FDS;f++)if(!t->fd[f].node){t->fd[f]=(struct vf_fd){(unsigned)i+1,flags,0};return (int)f;}return -24;}
static inline int vf_open(const struct vf_fs *fs,struct vf_table *t,const char *path,unsigned flags){return vf_open_mode(fs,t,path,flags,-1);}
static inline struct vf_fd *vf_get(struct vf_table *t,unsigned f,unsigned flags){if(f>=VF_FDS||!t->fd[f].node||(t->fd[f].flags&flags)!=flags)return 0;return &t->fd[f];}
static inline int vf_close(struct vf_table *t,unsigned f){struct vf_fd *d=vf_get(t,f,0);if(!d)return -9;*d=(struct vf_fd){0};return 0;}
static inline int64_t vf_seek_limit(const struct vf_fs *fs,struct vf_table *t,unsigned f,int64_t off,unsigned whence,uint64_t limit){struct vf_fd *d=vf_get(t,f,0);if(!d)return -9;if(d->node>VF_NODES)return -29;const struct vf_node *v=&fs->node[d->node-1];if(v->type!=VF_REG)return -29;if(whence>2||limit>INT64_MAX)return -22;uint64_t base=whence==0?0:whence==1?d->pos:v->size;if(base>INT64_MAX||off<-(int64_t)base||off>(int64_t)limit-(int64_t)base)return -22;d->pos=(uint64_t)((int64_t)base+off);return (int64_t)d->pos;}
static inline int64_t vf_seek(const struct vf_fs *fs,struct vf_table *t,unsigned f,int64_t off,unsigned whence){struct vf_fd *d=vf_get(t,f,0);if(!d)return -9;if(d->node>VF_NODES)return -29;return vf_seek_limit(fs,t,f,off,whence,fs->node[d->node-1].size);}
static inline unsigned vf_available(const struct vf_node *v,const struct vf_fd *d,unsigned n){uint64_t left=d->pos<v->size?v->size-d->pos:0;return left<n?(unsigned)left:n;}
/* Return next immediate child, without advancing cursor until caller copies it. */
static inline int vf_next(const struct vf_fs *fs,const struct vf_fd *d,unsigned *next,const char **name){const char *base=fs->node[d->node-1].path;unsigned len=0;while(base[len])len++;for(unsigned i=d->pos<fs->count?(unsigned)d->pos:fs->count;i<fs->count;i++){if(!fs->node[i].type)continue;const char *p=fs->node[i].path;unsigned j=0;while(j<len&&p[j]==base[j])j++;if(j!=len||!p[j])continue;if(len>1){if(p[j]!='/')continue;j++;}const char *s=p+j;while(p[j]&&p[j]!='/')j++;if(p[j]||p+j==s)continue;*next=i+1;*name=s;return (int)(p+j-s);}return 0;}
/* Simple immutable archive: magic, little-endian count, then 64-byte paths,
 * u32 size and u32 reserved; payloads are padded to eight bytes. */
static inline uint32_t vf_u32(const unsigned char *p){return (uint32_t)p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
static inline int vf_parent(const struct vf_fs *fs,const char *path){char parent[VF_PATH];unsigned n=0,last=0;while(path[n]){if(path[n]=='/')last=n;parent[n]=path[n];n++;}parent[last?last:1]=0;int i=vf_lookup(fs,parent);return i>=0&&fs->node[i].type==VF_DIR;}
static inline int vf_archive(struct vf_fs *fs,const unsigned char *p,size_t n){if(n<8||vf_u32(p)!=0x31465256)return -22;unsigned count=vf_u32(p+4);p+=8;n-=8;if(count>VF_NODES-fs->count)return -22;for(unsigned i=0;i<count;i++){if(n<72)return -22;unsigned k=0;while(k<VF_PATH&&p[k])k++;if(k==VF_PATH||vf_u32(p+68)||!vf_path_ok((const char*)p)||!vf_parent(fs,(const char*)p))return -22;unsigned size=vf_u32(p+64);if(size>8u*1024u*1024u)return -22;size_t pad=(size_t)size+7;pad&=~(size_t)7;if(pad>n-72||vf_add(fs,(const char*)p,VF_REG,p+72,size)<0)return -22;p+=72+pad;n-=72+pad;}return n?-22:0;}
#endif
