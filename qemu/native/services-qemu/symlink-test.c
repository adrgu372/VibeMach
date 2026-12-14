#define VM_RANGE_TEST_MAIN old_range_main
#include "range-test.c"
#undef VM_RANGE_TEST_MAIN
static int symlink_op(const char *path,const char *target){return md_operation(&t,&s,&v,&p,MD_SYMLINK,path,0,(const unsigned char*)target,strlen(target));}
static void resolve(const char *cwd,const char *path,unsigned follow,unsigned missing,const char *expected,int rc){char out[VF_PATH];assert(vf_resolve(&v,cwd,path,follow,missing,out)==rc);if(!rc)assert(!strcmp(out,expected));}
static unsigned crash_link(struct image *i,unsigned op,const char *path,const char *value){
    unsigned char *old=malloc(SIZE),*final=malloc(SIZE);assert(old&&final);memcpy(old,i->p,SIZE);memcpy(i->stable,i->p,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));unsigned j=t.journal,jl=t.jlen;
    const unsigned char *data=op==MD_SYMLINK?(const unsigned char*)value:0;unsigned len=data?strlen(value):0;const char *dest=op==MD_RENAME?value:0;
    assert(!md_operation(&t,&s,&v,&p,op,path,dest,data,len));unsigned ops=i->ops;memcpy(final,i->p,SIZE);unsigned a=0,b=0;
    for(unsigned mode=0;mode<2;mode++)for(unsigned cut=1;cut<=ops;cut++){
        memcpy(i->p,old,SIZE);memcpy(i->stable,old,SIZE);i->cut=cut;i->ops=0;i->immediate=mode;assert(!mount_image(i));assert(md_operation(&t,&s,&v,&p,op,path,dest,data,len)==-5&&t.failed);
        memcpy(i->p,i->stable,SIZE);i->cut=0;assert(replay(i)>=0);assert(!mount_image(i));const unsigned char *expect;
        if(!memcmp(i->p,old,j*TX_BS)&&!memcmp(i->p+(j+jl)*TX_BS,old+(j+jl)*TX_BS,SIZE-(j+jl)*TX_BS)){expect=old;a++;}else{expect=final;b++;}assert(!memcmp(i->p,expect,j*TX_BS)&&!memcmp(i->p+(j+jl)*TX_BS,expect+(j+jl)*TX_BS,SIZE-(j+jl)*TX_BS));
    }
    assert(a&&b);memcpy(i->p,final,SIZE);memcpy(i->stable,final,SIZE);i->cut=i->ops=i->immediate=0;assert(!mount_image(i));free(old);free(final);printf("[SYMLINK] PASS op %u: %u crash cuts (%u old, %u new)\n",op,ops*2,a,b);fflush(stdout);return ops*2;
}
int main(int argc,char **argv){
    assert(argc==3);struct image i={.p=malloc(SIZE),.stable=malloc(SIZE)};assert(i.p&&i.stable);FILE *f=fopen(argv[1],"rb");assert(f&&fread(i.p,1,SIZE,f)==SIZE&&!fclose(f));memcpy(i.stable,i.p,SIZE);assert(!mount_image(&i));unsigned initial=s.fs.free_blocks;
    assert(!md_operation(&t,&s,&v,&p,MD_MKDIR,"/disk/posixdir",0,0,0));assert(!md_operation(&t,&s,&v,&p,MD_CREATE,"/disk/posixdir/note",0,(const unsigned char*)"native-sdk",10));
    assert(symlink_op("/disk/posixdir/bad","")==-22);char limit[61];memset(limit,'a',60);limit[60]=0;assert(symlink_op("/disk/posixdir/bad",limit)==-22);limit[59]=0;assert(!symlink_op("/disk/posixdir/longest",limit));remove_file("/disk/posixdir/longest");
    const char *path="/disk/posixdir/link",*moved="/disk/posixdir/moved";unsigned cuts=crash_link(&i,MD_SYMLINK,path,"note");
    assert(info(path).mode==0xa1ff&&info(path).sectors==0&&!strcmp(v.node[node(path)].link,"note"));
    assert(!symlink_op("/disk/dirlink","posixdir")&&!symlink_op("/disk/abs","/disk/posixdir/note")&&!symlink_op("/disk/posixdir/dangling","missing")&&!symlink_op("/disk/posixdir/cycle","cycle"));
    resolve("/disk/posixdir","../dirlink/./link",1,0,"/disk/posixdir/note",0);
    resolve("/disk","abs",1,0,"/disk/posixdir/note",0);resolve("/","/disk/dirlink/../hello.txt",1,0,"/disk/hello.txt",0);
    resolve("/disk/posixdir","link",0,0,path,0);resolve("/disk/posixdir","link/",0,0,0,-20);
    resolve("/disk/posixdir","dangling",1,0,0,-2);resolve("/disk/posixdir","cycle",1,0,0,-40);resolve("/disk/posixdir","note/..",1,0,0,-20);
    resolve("/disk","dirlink/.config",0,1,"/disk/posixdir/.config",0);resolve("/","/disk/abs/child",1,1,0,-20);
    resolve("/disk/posixdir","../../../",1,0,"/",0);resolve("/disk/posixdir","",1,0,0,-2);
    assert(!mount_image(&i));resolve("/disk","dirlink/link",1,0,"/disk/posixdir/note",0);
    cuts+=crash_link(&i,MD_RENAME,path,moved);assert(vf_lookup(&v,path)==-2);resolve("/disk/posixdir","moved",1,0,"/disk/posixdir/note",0);save(argv[2],"symlinks.ext4",i.p);
    cuts+=crash_link(&i,MD_UNLINK,moved,0);remove_file("/disk/dirlink");remove_file("/disk/abs");remove_file("/disk/posixdir/dangling");remove_file("/disk/posixdir/cycle");remove_file("/disk/posixdir/note");assert(!md_operation(&t,&s,&v,&p,MD_RMDIR,"/disk/posixdir",0,0,0));assert(!mount_image(&i)&&s.fs.free_blocks==initial);save(argv[2],"symlink-clean.ext4",i.p);
    printf("[SYMLINK] PASS %u crash cuts, fast inode format, relative/absolute paths, loops, dangling links and cleanup\n",cuts);free(i.p);free(i.stable);return 0;
}
