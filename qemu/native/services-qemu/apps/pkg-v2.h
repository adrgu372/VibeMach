/* SPDX-License-Identifier: GPL-3.0-only */
/* VPKG2: same authenticated header as v1; reserved is entry count.
 * All integers LE, records followed by 8-byte aligned file data. */
#define P2_MAX (1024u*1024u)
#define P2_FILE_MAX (256u*1024u)
#define P2_COUNT 8u
struct p2_entry {char path[32];uint32_t offset,size;uint8_t digest[32];};
_Static_assert(sizeof(struct p2_entry)==72,"VPKG2 entry ABI");
static size_t p2_pad(size_t n){return (n+7u)&~(size_t)7u;}
static void p2_hash(const void *p,size_t n,uint8_t out[32]){struct pkg_sha256 h;pkg_sha_init(&h);pkg_sha_add(&h,p,n);pkg_sha_finish(&h,out);}
static int p2_path(const char *p,unsigned i){
    if(!canonical_field(p,32))return 0;
    if(!i)return !strcmp(p,"main");
    if(!strcmp(p,"LICENSE"))return 1;
    const char *leaf=0;
    if(!strncmp(p,"share/",6))leaf=p+6;
    else if(!strncmp(p,"lib/",4))leaf=p+4;
    else if(!strncmp(p,"include/",8))leaf=p+8;
    if(!leaf||!*leaf||*leaf=='.')return 0;
    for(;*leaf;leaf++){char c=*leaf;if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||digit(c)||c=='.'||c=='_'||c=='-'))return 0;}
    return 1;
}
static int p2_join(char out[PATH_BYTES],const char *base,const char *leaf){int n=vibe_snprintf(out,PATH_BYTES,"%s/%s",base,leaf);return n<0||(unsigned)n>=PATH_BYTES?-36:0;}
static int p2_elf(const void *data,size_t size){uint8_t perm[NM_EXT_PAGES];uint64_t entry;unsigned ext;return nm_elf_profile(data,size,perm,&entry,&ext)?-8:0;}
static int p2_header(const struct package_header *h){return !memcmp(h->magic,"VPKG",4)&&h->format==2&&h->reserved>=1&&h->reserved<=P2_COUNT&&h->payload_bytes>=h->reserved*sizeof(struct p2_entry)&&h->payload_bytes<=P2_MAX-sizeof(*h)&&canonical_field(h->name,sizeof(h->name))&&valid_name(h->name)&&canonical_field(h->version,sizeof(h->version))&&valid_version(h->version);}
static int p2_table(const struct package_header *h,const struct p2_entry *e){
    if(!p2_header(h))return -74;
    size_t off=h->reserved*sizeof(*e);char base[PATH_BYTES],path[PATH_BYTES];
    if(paths(h->name,h->version,base)||p2_join(path,base,"manifest"))return -36;
    for(unsigned i=0;i<h->reserved;i++){
        if(!p2_path(e[i].path,i)||e[i].offset!=off||e[i].size>P2_FILE_MAX||p2_pad(e[i].size)>h->payload_bytes-off)return -74;
        if(!i&&e[i].size<sizeof(NmElf64Ehdr))return -8;
        if(p2_join(path,base,e[i].path))return -36;
        for(unsigned j=0;j<i;j++)if(!strcmp(e[i].path,e[j].path))return -74;
        off+=p2_pad(e[i].size);
    }
    return off==h->payload_bytes?0:-74;
}
static int p2_validate(const struct package *p){
    const struct package_header *h=&p->header;const struct p2_entry *e=p->payload;
    int rc=p2_table(h,e);if(rc)return rc;
    const uint8_t *b=p->payload;uint8_t digest[32];
    for(unsigned i=0;i<h->reserved;i++){
        p2_hash(b+e[i].offset,e[i].size,digest);if(memcmp(digest,e[i].digest,32))return -84;
        for(size_t j=e[i].size;j<p2_pad(e[i].size);j++)if(b[e[i].offset+j])return -74;
    }
    return p2_elf(b+e[0].offset,e[0].size);
}
