#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "launch.h"
#include "argv.h"
static uint64_t word(const unsigned char *s){uint64_t v=0;for(unsigned i=0;i<8;i++)v|=(uint64_t)s[i]<<(8*i);return v;}
int main(void){
 unsigned char mem[16384];struct vm_launch_data data={.argc=3,.envc=2,.argv={"/bin/tool","","two words"},.envp={"PATH=/bin","TERM=vt100"}};uint64_t sp,top=0x80200000;
 assert(!vm_launch_stack(mem,sizeof(mem),top,&data,&sp)&&!(sp&15));unsigned char *p=mem+(sp-(top-sizeof(mem)));assert(word(p)==3);
 for(unsigned i=0;i<3;i++){uint64_t a=word(p+8*(i+1));assert(a>=sp&&a<top&&!strcmp((char*)mem+(a-(top-sizeof(mem))),data.argv[i]));}assert(!word(p+32));
 for(unsigned i=0;i<2;i++){uint64_t a=word(p+8*(i+5));assert(!strcmp((char*)mem+(a-(top-sizeof(mem))),data.envp[i]));}assert(!word(p+56)&&!word(p+64)&&!word(p+72));
 memset(data.argv[1],'a',VM_ARG_BYTES);assert(vm_launch_stack(mem,sizeof(mem),top,&data,&sp)==-7);data.argc=VM_ARG_MAX+1;assert(vm_launch_stack(mem,sizeof(mem),top,&data,&sp)==-22);
 char line[]="  /bin/tool  'two words' \"\" escaped\\ space a\"b\"c";char *argv[16];assert(vm_split_words(line,argv,16)==5&&!strcmp(argv[0],"/bin/tool")&&!strcmp(argv[1],"two words")&&!strcmp(argv[2],"")&&!strcmp(argv[3],"escaped space")&&!strcmp(argv[4],"abc"));
 char invalid[]="a 'b";assert(vm_split_words(invalid,argv,16)==-22);char limit[]="a b";assert(vm_split_words(limit,argv,1)==-7);
 puts("[LAUNCH] PASS aligned initial stack, argv/envp, malformed strings and shell quoting");return 0;
}
