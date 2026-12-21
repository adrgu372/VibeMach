/* SPDX-License-Identifier: GPL-3.0-only */
static int p2_regular(const char *path,struct vm_stat *st){int rc=metadata(path,MODE_FILE,st);return rc?rc:st->links!=1?-17:0;}
static int p2_read_file(const char *path,void *buf,size_t n){
    struct vm_stat st;int rc=p2_regular(path,&st);if(rc)return rc;if(st.size!=n)return -74;
    long fd=vibe_open(path,VM_O_READ);if(fd<0)return -vibe_errno;
    rc=read_exact((unsigned)fd,buf,n);if(!rc)rc=read_eof((unsigned)fd);vibe_close((unsigned)fd);return rc;
}
static int p2_equal_file(const char *path,const void *buf,size_t n){
    struct vm_stat st;int rc=p2_regular(path,&st);if(rc)return rc;if(st.size!=n)return -17;
    long fd=vibe_open(path,VM_O_READ);if(fd<0)return -vibe_errno;
    uint8_t b[4096];const uint8_t *src=buf;
    while(n&&!rc){size_t k=n<sizeof(b)?n:sizeof(b);rc=read_exact((unsigned)fd,b,k);if(!rc&&memcmp(b,src,k))rc=-17;n-=k;src+=k;}
    if(!rc)rc=read_eof((unsigned)fd);vibe_close((unsigned)fd);return rc;
}
static int p2_create_same(const char *path,const void *buf,size_t n){
    int rc=fs_error(vibe_create(path,buf,n));return rc==-17?p2_equal_file(path,buf,n):rc;
}
static int p2_parent(const char *base,const char *rel,int create){
    const char *slash=strchr(rel,'/');if(!slash)return 0;char dir[32],path[PATH_BYTES];size_t n=(size_t)(slash-rel);memcpy(dir,rel,n);dir[n]=0;
    int rc=p2_join(path,base,dir);return rc?rc:mkdir_checked(path,create);
}
struct p2_manifest {struct package_header h;struct p2_entry e[P2_COUNT];};
static int p2_read_manifest(const char *name,const char *version,struct p2_manifest *m,char base[PATH_BYTES]){
    char path[PATH_BYTES];struct vm_stat st;int rc=paths(name,version,base);
    if(!rc)rc=mkdir_checked(INSTALL_ROOT,0);if(!rc){char folder[PATH_BYTES];rc=paths(name,0,folder);if(!rc)rc=mkdir_checked(folder,0);}
    if(!rc)rc=mkdir_checked(base,0);if(!rc)rc=p2_join(path,base,"manifest");if(!rc)rc=p2_regular(path,&st);if(rc)return rc;
    if(st.size<sizeof(m->h)+sizeof(m->e[0])||st.size>sizeof(*m))return -74;
    memset(m,0,sizeof(*m));rc=p2_read_file(path,m,(size_t)st.size);if(rc)return rc;
    if(!p2_header(&m->h)||strcmp(m->h.name,name)||strcmp(m->h.version,version)||st.size!=sizeof(m->h)+m->h.reserved*sizeof(m->e[0]))return -74;
    return p2_table(&m->h,m->e);
}
/* Verify every stored file and reconstruct the authenticated archive digest.
 * The local disk is trusted to the same extent as other local executable files. */
static int p2_check_release(const char *name,const char *version,char exe[PATH_BYTES],int verbose){
    struct p2_manifest m;char base[PATH_BYTES],path[PATH_BYTES];int rc=p2_read_manifest(name,version,&m,base);if(rc)return rc;
    struct pkg_sha256 all;pkg_sha_init(&all);pkg_sha_add(&all,&m.h,offsetof(struct package_header,digest));pkg_sha_add(&all,m.e,m.h.reserved*sizeof(m.e[0]));
    uint8_t b[4096],digest[32],zero[8]={0};
    for(unsigned i=0;i<m.h.reserved;i++){
        struct p2_entry *e=&m.e[i];struct vm_stat st;rc=p2_parent(base,e->path,0);if(!rc)rc=p2_join(path,base,e->path);if(!rc)rc=p2_regular(path,&st);if(rc)return rc;if(st.size!=e->size)return -84;
        long fd=vibe_open(path,VM_O_READ);if(fd<0)return -vibe_errno;struct pkg_sha256 one;pkg_sha_init(&one);size_t left=e->size;
        while(left&&!rc){size_t k=left<sizeof(b)?left:sizeof(b);rc=read_exact((unsigned)fd,b,k);if(!rc){pkg_sha_add(&one,b,k);pkg_sha_add(&all,b,k);}left-=k;}
        if(!rc)rc=read_eof((unsigned)fd);vibe_close((unsigned)fd);if(rc)return rc;pkg_sha_finish(&one,digest);if(memcmp(digest,e->digest,32))return -84;
        pkg_sha_add(&all,zero,p2_pad(e->size)-e->size);if(verbose)vibe_printf("  %s %u bytes\n",e->path,e->size);
    }
    pkg_sha_finish(&all,digest);if(memcmp(digest,m.h.digest,32))return -84;
    return p2_join(exe,base,"main");
}
static int p2_install(const struct package *p){
    int rc=p2_validate(p);if(rc)return rc;
    const struct package_header *h=&p->header;const struct p2_entry *e=p->payload;const uint8_t *b=p->payload;
    char base[PATH_BYTES],folder[PATH_BYTES],path[PATH_BYTES],marker[PATH_BYTES];struct vm_stat st;
    rc=paths(h->name,0,folder);if(!rc)rc=paths(h->name,h->version,base);if(!rc)rc=p2_join(marker,base,"manifest");if(rc)return rc;
    rc=mkdir_checked(INSTALL_ROOT,1);if(!rc)rc=mkdir_checked(folder,1);if(!rc)rc=mkdir_checked(base,1);if(rc)return rc;
    struct p2_manifest m={0};m.h=*h;memcpy(m.e,e,h->reserved*sizeof(*e));size_t mlen=sizeof(m.h)+h->reserved*sizeof(*e);
    int present=metadata(marker,MODE_FILE,&st);if(!present){rc=p2_equal_file(marker,&m,mlen);if(rc)return rc;rc=p2_check_release(h->name,h->version,path,0);return rc?rc:save_active(h->name,h->version);}if(present!=-2)return present;
    for(unsigned i=0;i<h->reserved;i++){
        rc=p2_parent(base,e[i].path,1);if(!rc)rc=p2_join(path,base,e[i].path);if(!rc)rc=p2_create_same(path,b+e[i].offset,e[i].size);if(rc)return rc;
    }
    /* Marker is published only after all data has been committed. */
    rc=p2_create_same(marker,&m,mlen);if(!rc)rc=p2_check_release(h->name,h->version,path,0);
    return rc?rc:save_active(h->name,h->version);
}
/* Large archive creation: publish an exclusive temporary file with a no-replace rename.
 * Individual installed files remain within one EXT4 mutation transaction. */
#if defined(__aarch64__) && !defined(VPKG_HOST_TEST)
static long p2_call(unsigned n,uint64_t a,uint64_t b){register uint64_t x0 asm("x0")=a,x1 asm("x1")=b,x2 asm("x2")=0,x8 asm("x8")=n;asm volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory");return (long)x0;}
#elif defined(VPKG_HOST_TEST)
static long p2_call(unsigned n,uint64_t a,uint64_t b);
#else
static long p2_call(unsigned n,uint64_t a,uint64_t b){(void)n;(void)a;(void)b;return -38;}
#endif
static int p2_publish(const char *out,const uint8_t *b,size_t n){
    if(n<=P2_FILE_MAX)return fs_error(vibe_create(out,b,n));
    char tmp[PATH_BYTES];int z=vibe_snprintf(tmp,sizeof(tmp),"%s.part",out);if(z<0||(unsigned)z>=PATH_BYTES)return -36;
    int rc=fs_error(vibe_create(tmp,0,0));if(rc)return rc;
    long fd=vibe_open(tmp,VM_O_WRITE);if(fd<0)rc=-vibe_errno;else{
        for(size_t at=0;!rc&&at<n;){long r=vibe_write((unsigned)fd,b+at,n-at);if(r<=0)rc=r<0?-vibe_errno:-5;else at+=(size_t)r;}
        if(!rc)rc=(int)p2_call(51,(uint64_t)fd,0);int c=fs_error(vibe_close((unsigned)fd));if(!rc)rc=c;
    }
    if(!rc)rc=(int)p2_call(57,(uintptr_t)tmp,(uintptr_t)out);
    if(rc)vibe_unlink(tmp);return rc;
}
static int p2_build(int argc,char **argv){
    if(argc<5||!valid_name(argv[2]))return -22;
    const char *name=argv[2],*version=0,*exe=name,*out=0,*src[P2_COUNT]={0};
    char rel[P2_COUNT][32]={{0}};strcpy(rel[0],"main");unsigned count=1;
    for(int i=3;i<argc;i++){
        const char *opt=argv[i];if(++i>=argc)return -22;const char *arg=argv[i];
        if(!strcmp(opt,"--version")&&!version)version=arg;
        else if(!strcmp(opt,"--exe")&&exe==name)exe=arg;
        else if(!strcmp(opt,"--output")&&!out)out=arg;
        else if(!strcmp(opt,"--add")&&count<P2_COUNT){const char *eqp=strchr(arg,'=');if(!eqp||eqp==arg||!eqp[1]||eqp-arg>=32)return -22;memcpy(rel[count],arg,(size_t)(eqp-arg));src[count++]=eqp+1;}
        else return -22;
    }
    if(!version||!valid_version(version))return -22;src[0]=exe;
    char output[PATH_BYTES];if(!out){int n=vibe_snprintf(output,sizeof(output),"%s-%s-arm64.vpkg",name,version);if(n<0||(unsigned)n>=PATH_BYTES)return -36;out=output;}
    uint8_t *buf=vibe_map_any(P2_MAX);if(!buf)return -vibe_errno;memset(buf,0,P2_MAX);
    struct package_header *h=(void*)buf;struct p2_entry *e=(void*)(buf+sizeof(*h));memcpy(h->magic,"VPKG",4);h->format=2;h->reserved=count;strcpy(h->name,name);strcpy(h->version,version);
    size_t off=count*sizeof(*e);int rc=0;
    for(unsigned i=0;i<count&&!rc;i++){
        strcpy(e[i].path,rel[i]);if(!p2_path(e[i].path,i)){rc=-22;break;}
        struct vm_stat st;rc=metadata(src[i],MODE_FILE,&st);if(rc)break;
        if(st.size>P2_FILE_MAX||p2_pad(st.size)>P2_MAX-sizeof(*h)-off){rc=-27;break;}
        e[i].offset=(uint32_t)off;e[i].size=(uint32_t)st.size;
        rc=p2_read_file(src[i],buf+sizeof(*h)+off,e[i].size);if(rc)break;
        p2_hash(buf+sizeof(*h)+off,e[i].size,e[i].digest);off+=p2_pad(e[i].size);
    }
    h->payload_bytes=(uint32_t)off;struct package p={.header=*h,.payload=e};if(!rc)rc=p2_validate(&p);
    if(!rc){struct pkg_sha256 hash;pkg_sha_init(&hash);pkg_sha_add(&hash,h,offsetof(struct package_header,digest));pkg_sha_add(&hash,e,off);pkg_sha_finish(&hash,h->digest);rc=p2_publish(out,buf,sizeof(*h)+off);}
    if(!rc)vibe_printf("[VIBEPKG] built %s (VPKG2, %u files, local unsigned)\n",out,count);vibe_unmap(buf,P2_MAX);return rc;
}
static int p2_resolve(const char *name,const char *version,char exe[PATH_BYTES],int verbose){
    char base[PATH_BYTES],folder[PATH_BYTES];struct vm_stat st;int rc=paths(name,0,folder);if(!rc)rc=mkdir_checked(INSTALL_ROOT,0);if(!rc)rc=mkdir_checked(folder,0);if(!rc)rc=paths(name,version,base);if(rc)return rc;
    if(vibe_lstat(base,&st))return -vibe_errno;
    if((st.mode&MODE_MASK)==MODE_DIRECTORY)return p2_check_release(name,version,exe,verbose);
    if((st.mode&MODE_MASK)!=MODE_FILE)return -22;strcpy(exe,base);if(verbose)vibe_printf("  VPKG1 executable, %u bytes (legacy, no installed manifest)\n",(unsigned)st.size);return 0;
}
static int p2_info(const char *name){char version[VERSION_LIMIT+1],exe[PATH_BYTES];int rc=read_active(name,version);if(rc)return rc;vibe_printf("%s %s\n",name,version);return p2_resolve(name,version,exe,1);}
static int p2_remove(const char *name){char folder[PATH_BYTES],path[PATH_BYTES];struct vm_stat st;int rc=paths(name,0,folder);if(!rc)rc=mkdir_checked(INSTALL_ROOT,0);if(!rc)rc=mkdir_checked(folder,0);if(!rc)rc=active_path(name,path);if(!rc)rc=metadata(path,MODE_FILE,&st);if(!rc)rc=fs_error(vibe_unlink(path));if(!rc)vibe_printf("[VIBEPKG] removed %s from active applications; versions retained for rollback\n",name);return rc;}
