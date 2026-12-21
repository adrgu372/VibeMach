/* SPDX-License-Identifier: GPL-3.0-only */
/* VPKG3: 64-bit lengths, bounded metadata, streaming SHA256 + writes.
 * Local packages are explicitly trusted; signed envelope uses VUPD v1.
 * Releases remain immutable. No global rollback across dependencies. */
#include "abi/storage_limits.h"
#define P3_COUNT 768u
#define P3_DEPS 32u
#define P3_DEPTH 12u
struct p3_header {
    char magic[4]; uint32_t format, files, deps; uint64_t payload;
    char name[32], version[16]; uint8_t digest[32];
};
struct p3_dep { char name[32], version[16]; };
struct p3_entry { char path[64]; uint64_t size; uint8_t digest[32]; };
struct p3_meta { struct p3_header h; struct p3_dep d[P3_DEPS]; struct p3_entry e[P3_COUNT]; };
_Static_assert(sizeof(struct p3_header)==104 && offsetof(struct p3_header,digest)==72,"VPKG3 header ABI");
_Static_assert(sizeof(struct p3_dep)==48 && sizeof(struct p3_entry)==104,"VPKG3 table ABI");
#define P3_MAP ((sizeof(struct p3_meta)+NM_PG-1)&~(size_t)(NM_PG-1))
static struct p3_meta *p3_alloc(void){struct p3_meta *m=vibe_map_any(P3_MAP);if(m)memset(m,0,P3_MAP);return m;}
static int p3_header_ok(const struct p3_header *h){
    return !memcmp(h->magic,"VPK3",4)&&h->format==3&&h->files&&h->files<=P3_COUNT&&h->deps<=P3_DEPS&&
        canonical_field(h->name,32)&&valid_name(h->name)&&canonical_field(h->version,16)&&valid_version(h->version);
}
static int p3_path_ok(const char *p){
    if(!canonical_field(p,64))return 0;
    if(!strcmp(p,"main")||!strcmp(p,"LICENSE"))return 1;
    if(strncmp(p,"include/",8)&&strncmp(p,"lib/",4)&&strncmp(p,"share/",6)&&strncmp(p,"src/",4)&&strncmp(p,"bin/",4))return 0;
    int start=1;
    for(;*p;p++){char c=*p;if(c=='/'){if(start)return 0;start=1;continue;}
        if(start&&c=='.')return 0;
        if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||digit(c)||c=='.'||c=='_'||c=='-'))return 0;start=0;}
    return !start;
}
static int p3_meta_ok(const struct p3_meta *m){
    const struct p3_header *h=&m->h;if(!p3_header_ok(h))return -74;
    char base[64],path[64];if(paths(h->name,h->version,base)||p2_join(path,base,"manifest3"))return -36;
    uint64_t total=0;
    for(unsigned i=0;i<h->deps;i++){const struct p3_dep *d=m->d+i;
        if(!canonical_field(d->name,32)||!valid_name(d->name)||!canonical_field(d->version,16)||!valid_version(d->version)||!strcmp(h->name,d->name))return -74;
        for(unsigned j=0;j<i;j++)if(!strcmp(d->name,m->d[j].name))return -74;}
    for(unsigned i=0;i<h->files;i++){const struct p3_entry *e=m->e+i;
        if(!p3_path_ok(e->path)||e->size>VM_EXT4_FILE_MAX||e->size>UINT64_MAX-total||p2_join(path,base,e->path))return -74;
        if(!strcmp(e->path,"main")&&(e->size<sizeof(NmElf64Ehdr)||e->size>NM_EXT_FILE_MAX))return -8;
        for(unsigned j=0;j<i;j++){const char *q=m->e[j].path;size_t a=strlen(e->path),b=strlen(q);
            if(!strcmp(q,e->path)||(a<b&&!strncmp(q,e->path,a)&&q[a]=='/')||(b<a&&!strncmp(e->path,q,b)&&e->path[b]=='/'))return -74;}
        total+=e->size;}
    return total==h->payload?0:-74;
}
static int p3_read_meta(unsigned fd,struct p3_meta *m){
    int rc=read_exact(fd,&m->h,sizeof(m->h));if(rc)return rc;if(!p3_header_ok(&m->h))return -74;
    rc=read_exact(fd,m->d,m->h.deps*sizeof(m->d[0]));if(!rc)rc=read_exact(fd,m->e,m->h.files*sizeof(m->e[0]));return rc?rc:p3_meta_ok(m);
}
static void p3_hash_meta(struct pkg_sha256 *all,const struct p3_meta *m){
    pkg_sha_init(all);pkg_sha_add(all,&m->h,offsetof(struct p3_header,digest));
    pkg_sha_add(all,m->d,m->h.deps*sizeof(m->d[0]));pkg_sha_add(all,m->e,m->h.files*sizeof(m->e[0]));
}
static int p3_write(unsigned fd,const void *data,size_t bytes){
    const uint8_t *p=data;while(bytes){long n=vibe_write(fd,p,bytes);if(n<=0)return n<0?-vibe_errno:-5;p+=n;bytes-=(size_t)n;}return 0;
}
static int p3_write_meta(unsigned fd,const struct p3_meta *m){
    int rc=p3_write(fd,&m->h,sizeof(m->h));if(!rc)rc=p3_write(fd,m->d,m->h.deps*sizeof(m->d[0]));if(!rc)rc=p3_write(fd,m->e,m->h.files*sizeof(m->e[0]));return rc;
}
static int p3_elf_check(unsigned fd,uint64_t size){
    if(size<sizeof(NmElf64Ehdr)||size>NM_EXT_FILE_MAX)return -8;
    size_t map=((size_t)size+NM_PG-1)&~(size_t)(NM_PG-1);
    void *p=vibe_map_any(map);if(!p)return -vibe_errno;memset(p,0,map);
    int rc=read_exact(fd,p,(size_t)size);if(!rc)rc=p2_elf(p,(size_t)size);vibe_unmap(p,map);return rc;
}
/* Read in small fixed chunks, optionally write to staged file, validate digest. */
static int p3_stream(unsigned fd,int out,const struct p3_entry *e,struct pkg_sha256 *all){
    uint8_t b[4096],digest[32];struct pkg_sha256 one;pkg_sha_init(&one);
    uint64_t left=e->size;int rc=0;
    while(left&&!rc){size_t n=left<sizeof(b)?(size_t)left:sizeof(b);rc=read_exact(fd,b,n);if(rc)break;
        pkg_sha_add(&one,b,n);if(all)pkg_sha_add(all,b,n);if(out>=0)rc=p3_write((unsigned)out,b,n);left-=n;}
    if(rc)return rc;pkg_sha_finish(&one,digest);return memcmp(e->digest,digest,32)?-84:0;
}
static int p3_seek(unsigned fd,uint64_t offset){return vibe_lseek(fd,(int64_t)offset,0)<0?-vibe_errno:0;}
static uint64_t p3_data_offset(const struct p3_meta *m,int signed_file){return (signed_file?sizeof(struct update_envelope):0)+sizeof(m->h)+m->h.deps*sizeof(m->d[0])+m->h.files*sizeof(m->e[0]);}
static int p3_verify_archive(unsigned fd,struct p3_meta *m,const uint8_t *key){
    struct update_envelope envelope;int rc=0;
    if(key){rc=read_exact(fd,&envelope,sizeof(envelope));if(!rc&&(memcmp(envelope.magic,"VUPD",4)||envelope.version!=1))rc=-74;}
    if(!rc)rc=p3_read_meta(fd,m);if(rc)return rc;
    struct pkg_sha256 all;p3_hash_meta(&all,m);
    uint64_t off=p3_data_offset(m,key!=0);
    for(unsigned i=0;i<m->h.files&&!rc;i++){
        struct p3_entry *e=m->e+i;
        if(!strcmp(e->path,"main")){rc=p3_elf_check(fd,e->size);if(!rc)rc=p3_seek(fd,off);}
        if(!rc)rc=p3_stream(fd,-1,e,&all);off+=e->size;
    }
    if(!rc)rc=read_eof(fd);uint8_t digest[32];pkg_sha_finish(&all,digest);
    if(!rc&&memcmp(digest,m->h.digest,32))rc=-84;if(!rc&&key)rc=validate_signature(&envelope,key,digest);return rc;
}
static int p3_parents(const char *base,const char *rel,int create){
    char path[64];if(p2_join(path,base,rel))return -36;size_t start=strlen(base)+1;
    for(size_t i=start;path[i];i++)if(path[i]=='/'){path[i]=0;int rc=mkdir_checked(path,create);path[i]='/';if(rc)return rc;}return 0;
}
static int p3_verify_file(const char *path,const struct p3_entry *e,struct pkg_sha256 *all){
    struct vm_stat st;int rc=p2_regular(path,&st);if(rc)return rc;if(st.size!=e->size)return -84;
    long fd=vibe_open(path,VM_O_READ);if(fd<0)return -vibe_errno;
    if(!strcmp(e->path,"main")){rc=p3_elf_check((unsigned)fd,e->size);if(!rc)rc=p3_seek((unsigned)fd,0);}
    if(!rc)rc=p3_stream((unsigned)fd,-1,e,all);if(!rc)rc=read_eof((unsigned)fd);vibe_close((unsigned)fd);return rc;
}
static int p3_load_installed(const char *name,const char *version,struct p3_meta *m,char base[64]){
    char path[64];int rc=paths(name,version,base);if(!rc)rc=mkdir_checked(base,0);if(!rc)rc=p2_join(path,base,"manifest3");if(rc)return rc;
    struct vm_stat st;rc=p2_regular(path,&st);if(rc)return rc;
    long fd=vibe_open(path,VM_O_READ);if(fd<0)return -vibe_errno;rc=p3_read_meta((unsigned)fd,m);if(!rc)rc=read_eof((unsigned)fd);vibe_close((unsigned)fd);
    if(!rc&&(strcmp(m->h.name,name)||strcmp(m->h.version,version)))rc=-74;return rc;
}
static int p3_release(const char *name,const char *version,char exe[64],int verbose,unsigned depth){
    if(depth>=P3_DEPTH)return -40;struct p3_meta *m=p3_alloc();if(!m)return -vibe_errno;
    char base[64],path[64];int rc=p3_load_installed(name,version,m,base);exe[0]=0;
    if(!rc){struct pkg_sha256 all;p3_hash_meta(&all,m);
        for(unsigned i=0;i<m->h.files&&!rc;i++){
            const struct p3_entry *e=m->e+i;rc=p3_parents(base,e->path,0);if(!rc)rc=p2_join(path,base,e->path);
            if(!rc)rc=p3_verify_file(path,e,&all);if(!rc&&!strcmp(e->path,"main"))strcpy(exe,path);
            if(!rc&&verbose)vibe_printf("  %s (%llu bytes)\n",e->path,(unsigned long long)e->size);}
        uint8_t digest[32];pkg_sha_finish(&all,digest);if(!rc&&memcmp(digest,m->h.digest,32))rc=-84;}
    for(unsigned i=0;!rc&&i<m->h.deps;i++){
        char v[16],unused[64];rc=read_active(m->d[i].name,v);if(!rc&&strcmp(v,m->d[i].version))rc=-22;
        if(!rc)rc=p3_release(m->d[i].name,v,unused,0,depth+1);
        if(!rc&&verbose)vibe_printf("  requires %s %s\n",m->d[i].name,v);}
    vibe_unmap(m,P3_MAP);return rc;
}
static int p3_resolve(const char *name,const char *version,char exe[64],int verbose){
    char base[64],path[64];struct vm_stat st;int rc=paths(name,version,base);
    if(!rc)rc=p2_join(path,base,"manifest3");if(rc)return rc;
    if(!vibe_lstat(path,&st))return p3_release(name,version,exe,verbose,0);
    if(vibe_errno!=2&&vibe_errno!=20)return -vibe_errno;return p2_resolve(name,version,exe,verbose);
}
/* Exclusive staging path per release. Do not remove another installer's temporary
 * file; an interrupted install can be retried after removing .incoming. */
static int p3_stage(unsigned in,const char *base,const char *path,const struct p3_entry *e){
    struct vm_stat st;if(!vibe_lstat(path,&st)){
        int rc=p3_verify_file(path,e,0);return rc?rc:p3_stream(in,-1,e,0);}
    if(vibe_errno!=2)return -vibe_errno;
    char tmp[64];int rc=p2_join(tmp,base,".incoming");if(rc)return rc;
    rc=fs_error(vibe_create(tmp,0,0));if(rc)return rc;
    long out=vibe_open(tmp,VM_O_WRITE);if(out<0)rc=-vibe_errno;
    else{rc=p3_stream(in,(int)out,e,0);if(!rc)rc=(int)p2_call(51,(uint64_t)out,0);int c=fs_error(vibe_close((unsigned)out));if(!rc)rc=c;}
    if(!rc)rc=(int)p2_call(57,(uintptr_t)tmp,(uintptr_t)path);
    if(rc)vibe_unlink(tmp);return rc;
}
static int p3_manifest(const char *base,const struct p3_meta *m){
    char path[64],tmp[64];int rc=p2_join(path,base,"manifest3");if(!rc)rc=p2_join(tmp,base,".incoming");if(rc)return rc;
    struct vm_stat st;if(!vibe_lstat(path,&st)){
        struct p3_meta *old=p3_alloc();if(!old)return -vibe_errno;char unused[64];
        rc=p3_load_installed(m->h.name,m->h.version,old,unused);if(!rc&&memcmp(old->h.digest,m->h.digest,32))rc=-17;
        vibe_unmap(old,P3_MAP);return rc;}
    if(vibe_errno!=2)return -vibe_errno;rc=fs_error(vibe_create(tmp,0,0));if(rc)return rc;
    long fd=vibe_open(tmp,VM_O_WRITE);if(fd<0)rc=-vibe_errno;else{rc=p3_write_meta((unsigned)fd,m);if(!rc)rc=(int)p2_call(51,fd,0);int c=fs_error(vibe_close((unsigned)fd));if(!rc)rc=c;}
    if(!rc)rc=(int)p2_call(57,(uintptr_t)tmp,(uintptr_t)path);if(rc)vibe_unlink(tmp);return rc;
}
static int p3_install_tree(const char *file,const uint8_t *key,int install,int fetchdeps,
                           const char *want_name,const char *want_ver,struct p3_dep chain[P3_DEPTH],unsigned depth){
    if(depth>=P3_DEPTH)return -40;struct p3_meta *m=p3_alloc();if(!m)return -vibe_errno;
    long fd=vibe_open(file,VM_O_READ);if(fd<0){vibe_unmap(m,P3_MAP);return -vibe_errno;}
    int rc=p3_verify_archive((unsigned)fd,m,key);
    if(!rc&&want_name&&(strcmp(want_name,m->h.name)||strcmp(want_ver,m->h.version)))rc=-74;
    for(unsigned i=0;!rc&&i<depth;i++)if(!strcmp(chain[i].name,m->h.name))rc=-40;
    if(!rc&&install){
        strcpy(chain[depth].name,m->h.name);strcpy(chain[depth].version,m->h.version);
        for(unsigned i=0;i<m->h.deps&&!rc;i++){
            struct p3_dep *d=m->d+i;char ver[16],path[64],unused[64];rc=read_active(d->name,ver);
            if(!rc&&strcmp(ver,d->version)){rc=-17;break;}
            if((rc==-2&&fetchdeps)||(!rc&&key&&fetchdeps)){int n=vibe_snprintf(path,sizeof(path),"/disk/repo/%s-%s.%s",d->name,d->version,key?"vupd":"vpkg");
                rc=n<0||n>=64?-36:p3_install_tree(path,key,1,1,d->name,d->version,chain,depth+1);}
            else if(!rc){if(key)rc=-129;else rc=p3_release(d->name,ver,unused,0,0);}
        }
        char base[64],folder[64],path[64],exe[64];
        if(!rc)rc=paths(m->h.name,m->h.version,base);if(!rc)rc=paths(m->h.name,0,folder);
        if(!rc)rc=mkdir_checked(INSTALL_ROOT,1);if(!rc)rc=mkdir_checked(folder,1);if(!rc)rc=mkdir_checked(base,1);
        if(!rc){
            struct vm_stat st;rc=p2_join(path,base,"manifest3");
            if(!rc&&!vibe_lstat(path,&st)){
                rc=p3_manifest(base,m);if(!rc)rc=p3_release(m->h.name,m->h.version,exe,0,0);
                if(!rc)rc=save_active(m->h.name,m->h.version);
                goto installed_done;
            }else if(!rc&&vibe_errno!=2)rc=-vibe_errno;
        }
        if(!rc)rc=p3_seek((unsigned)fd,p3_data_offset(m,key!=0));
        for(unsigned i=0;!rc&&i<m->h.files;i++){struct p3_entry *e=m->e+i;
            rc=p3_parents(base,e->path,1);if(!rc)rc=p2_join(path,base,e->path);if(!rc)rc=p3_stage((unsigned)fd,base,path,e);}
        if(!rc)rc=read_eof((unsigned)fd);if(!rc)rc=p3_manifest(base,m);if(!rc)rc=p3_release(m->h.name,m->h.version,exe,0,0);
        if(!rc)rc=save_active(m->h.name,m->h.version);
installed_done: ;
    }
    if(!rc)vibe_printf("[VPKG3] %s %s %s (%u files)\n",install?"installed":"verified",m->h.name,m->h.version,m->h.files);
    vibe_close((unsigned)fd);vibe_unmap(m,P3_MAP);return rc;
}
static int p3_is_archive(const char *file,int signed_file){
    char magic[4];long fd=vibe_open(file,VM_O_READ);if(fd<0)return 0;
    int rc=signed_file?p3_seek((unsigned)fd,sizeof(struct update_envelope)):0;if(!rc)rc=read_exact((unsigned)fd,magic,4);
    vibe_close((unsigned)fd);return !rc&&!memcmp(magic,"VPK3",4);
}
static int p3_command(const char *file,const uint8_t *key,int install,int fetchdeps){
    struct p3_dep chain[P3_DEPTH]={0};return p3_install_tree(file,key,install,fetchdeps,0,0,chain,0);
}
/* Native builder. Header digest is written only after streaming input twice.
 * Source changes between passes fail the checksum check. */
static int p3_native_build(int argc,char **argv){
    if(argc<5||argc>64||!valid_name(argv[2]))return -22;
    struct p3_meta *m=p3_alloc();if(!m)return -vibe_errno;
    const char *src[64]={0},*version=0,*exe=argv[2],*output=0;unsigned data_only=0;
    struct p3_header *h=&m->h;memcpy(h->magic,"VPK3",4);h->format=3;strcpy(h->name,argv[2]);h->files=1;strcpy(m->e[0].path,"main");
    int rc=0;char out[64],tmp[64];
    for(int i=3;i<argc&&!rc;i++){
        const char *opt=argv[i];if(!strcmp(opt,"--data-only")){data_only=1;continue;}
        if(++i>=argc){rc=-22;break;}const char *arg=argv[i];
        if(!strcmp(opt,"--version")&&!version)version=arg;
        else if(!strcmp(opt,"--exe")&&exe==argv[2])exe=arg;
        else if(!strcmp(opt,"--output")&&!output)output=arg;
        else if(!strcmp(opt,"--add")&&h->files<64){
            const char *eq=strchr(arg,'=');if(!eq||eq==arg||!eq[1]||eq-arg>=64){rc=-22;break;}
            memcpy(m->e[h->files].path,arg,(size_t)(eq-arg));src[h->files++]=eq+1;
        }else if(!strcmp(opt,"--requires")&&h->deps<P3_DEPS){
            const char *eq=strchr(arg,'=');if(!eq||eq==arg||eq-arg>=32||!valid_version(eq+1)){rc=-22;break;}
            memcpy(m->d[h->deps].name,arg,(size_t)(eq-arg));strcpy(m->d[h->deps++].version,eq+1);
        }else rc=-22;
    }
    if(!rc&&(!version||!valid_version(version)))rc=-22;
    if(!rc){strcpy(h->version,version);src[0]=exe;if(data_only){if(exe!=argv[2]||h->files==1)rc=-22;else{
        h->files--;memmove(m->e,m->e+1,h->files*sizeof(m->e[0]));memmove(src,src+1,h->files*sizeof(src[0]));}}
    }
    if(!rc&&!output){int n=vibe_snprintf(out,sizeof(out),"%s-%s-arm64.vpkg",h->name,h->version);if(n<0||n>=64)rc=-36;else output=out;}
    uint8_t b[4096];
    for(unsigned i=0;!rc&&i<h->files;i++){
        struct p3_entry *e=m->e+i;struct vm_stat st;rc=p2_regular(src[i],&st);if(rc)break;
        if(st.size>VM_EXT4_FILE_MAX){rc=-27;break;}e->size=st.size;h->payload+=e->size;
        long fd=vibe_open(src[i],VM_O_READ);if(fd<0){rc=-vibe_errno;break;}
        if(!strcmp(e->path,"main")){rc=p3_elf_check((unsigned)fd,e->size);if(!rc)rc=p3_seek((unsigned)fd,0);}
        struct pkg_sha256 one;pkg_sha_init(&one);uint64_t left=e->size;
        while(!rc&&left){size_t n=left<sizeof(b)?(size_t)left:sizeof(b);rc=read_exact((unsigned)fd,b,n);if(!rc)pkg_sha_add(&one,b,n);left-=n;}
        if(!rc)rc=read_eof((unsigned)fd);vibe_close((unsigned)fd);pkg_sha_finish(&one,e->digest);
    }
    if(!rc)rc=p3_meta_ok(m);
    if(!rc){int n=vibe_snprintf(tmp,sizeof(tmp),"%s.part",output);if(n<0||n>=64)rc=-36;}
    if(!rc){struct vm_stat st;if(!vibe_lstat(output,&st))rc=-17;else if(vibe_errno!=2)rc=-vibe_errno;}
    int owned=0;if(!rc){rc=fs_error(vibe_create(tmp,0,0));owned=!rc;}
    if(!rc){
        long fd=vibe_open(tmp,VM_O_WRITE);if(fd<0)rc=-vibe_errno;
        else {
            rc=p3_write_meta((unsigned)fd,m);struct pkg_sha256 all;p3_hash_meta(&all,m);
            for(unsigned i=0;!rc&&i<h->files;i++){
                long in=vibe_open(src[i],VM_O_READ);if(in<0){rc=-vibe_errno;break;}
                rc=p3_stream((unsigned)in,(int)fd,m->e+i,&all);if(!rc)rc=read_eof((unsigned)in);vibe_close((unsigned)in);
            }
            if(!rc){pkg_sha_finish(&all,h->digest);rc=p3_seek((unsigned)fd,0);if(!rc)rc=p3_write_meta((unsigned)fd,m);}
            if(!rc)rc=(int)p2_call(51,(uint64_t)fd,0);int c=fs_error(vibe_close((unsigned)fd));if(!rc)rc=c;
        }
    }
    if(!rc)rc=(int)p2_call(57,(uintptr_t)tmp,(uintptr_t)output);
    if(rc&&owned)vibe_unlink(tmp);if(!rc)vibe_printf("[VPKG3] built %s (%u files)\n",output,h->files);vibe_unmap(m,P3_MAP);return rc;
}
