#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "vfs.h"
#include "native_elf.h"
int main(int argc,char **argv){
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);assert(!fseek(f,0,SEEK_END));long len=ftell(f);assert(len>8);rewind(f);unsigned char *b=malloc((size_t)len);assert(b&&fread(b,1,(size_t)len,f)==(size_t)len);fclose(f);
 struct vf_fs fs={0};assert(vf_add(&fs,"/",VF_DIR,0,0)==0);assert(vf_add(&fs,"/bin",VF_DIR,0,0)==1);assert(vf_add(&fs,"/sbin",VF_DIR,0,0)==2);assert(vf_add(&fs,"/etc",VF_DIR,0,0)==3);assert(vf_add(&fs,"/dev",VF_DIR,0,0)==4);assert(vf_add(&fs,"/dev/console",VF_CON,0,0)==5);assert(vf_add(&fs,"/dev/null",VF_NULL,0,0)==6);assert(vf_archive(&fs,b,(size_t)len)==0);
 const char *names[]={"/sbin/init","/bin/sh","/bin/hello","/bin/service","/sbin/windowserver","/bin/surface-client","/bin/vibepkg","/bin/vibesettings","/bin/nslookup","/bin/httpget","/bin/sshd","/bin/vibeutils","/bin/vibecalc","/bin/desktop"};for(unsigned k=0;k<sizeof(names)/sizeof(names[0]);k++){int i=vf_lookup(&fs,names[k]);assert(i>=0);uint8_t perm[NM_PAGES];uint64_t entry;assert(!nm_elf_plan(fs.node[i].data,fs.node[i].size,perm,&entry));assert(entry>=NM_BASE&&entry<NM_BASE+NM_IMAGE);}
 assert(!vf_path_ok("/../a")&&!vf_path_ok("/a//b")&&!vf_path_ok("relative")&&!vf_path_ok("/a/"));assert(vf_lookup(&fs,"/bad")==-2);assert(vf_add(&fs,"/bin",VF_DIR,0,0)<0);
 struct vf_table t={0},t2={0};assert(vf_open(&fs,&t,"/etc/motd",VF_WRITE)==-30);assert(vf_open(&fs,&t,"/etc/motd",0)==-22);int a=vf_open(&fs,&t,"/etc/motd",VF_READ),c=vf_open(&fs,&t,"/etc/motd",VF_READ);assert(a==0&&c==1);assert(vf_open(&fs,&t2,"/etc/motd",VF_READ)==0);assert(vf_seek(&fs,&t,a,8,0)==8);assert(t.fd[c].pos==0&&t2.fd[0].pos==0);assert(vf_seek(&fs,&t,a,-9,1)==-22);assert(vf_seek(&fs,&t,a,INT64_MAX,1)==-22);assert(vf_seek(&fs,&t,a,INT64_MIN,1)==-22);assert(vf_seek(&fs,&t,a,0,2)>0);assert(vf_available(&fs.node[t.fd[a].node-1],&t.fd[a],100)==0);assert(!vf_close(&t,a)&&vf_close(&t,a)==-9);assert(!vf_get(&t,a,VF_READ));assert(vf_open(&fs,&t,"/bin",VF_READ)==0);assert(vf_seek(&fs,&t,0,0,0)==-29);unsigned next=0;const char *name=0;
 const char *binaries[]={"sh","hello","service","surface-client","vibepkg","vibesettings","nslookup","httpget","sshd","vibeutils","vibecalc","desktop"};
 for(unsigned i=0;i<sizeof(binaries)/sizeof(binaries[0]);i++){
     assert(vf_next(&fs,&t.fd[0],&next,&name)==(int)strlen(binaries[i])&&strcmp(name,binaries[i])==0);
     t.fd[0].pos=next;
 }
 for(unsigned i=0;i<2;i++){const char *optional=i?"musl-test":"musl-probe";char path[64];snprintf(path,sizeof path,"/bin/%s",optional);int index=vf_lookup(&fs,path);if(index>=0){uint8_t perm[NM_PAGES];uint64_t entry;assert(!nm_elf_plan(fs.node[index].data,fs.node[index].size,perm,&entry));assert(vf_next(&fs,&t.fd[0],&next,&name)==(int)strlen(optional)&&!strcmp(name,optional));t.fd[0].pos=next;}}
 assert(!vf_next(&fs,&t.fd[0],&next,&name));
 for(unsigned k=2;k<VF_FDS;k++){assert(vf_open(&fs,&t,"/dev/null",3)==(int)k);}assert(vf_open(&fs,&t,"/dev/null",3)==-24);
 for(size_t n=0;n<(size_t)len;n++){struct vf_fs bad={0};assert(vf_archive(&bad,b,n)<0);}unsigned char tmp=b[0];b[0]=0;struct vf_fs bad={0};assert(vf_archive(&bad,b,(size_t)len)<0);b[0]=tmp;
 free(b);puts("[HOST] PASS archive bounds, ELF validation, directories, fd isolation, seek, exhaustion and readonly checks");return 0;
}
