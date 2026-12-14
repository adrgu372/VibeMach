#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "services.h"
int main(void){struct sv_state s={0};struct vf_table t={0};unsigned f[2];unsigned char b[SV_CAP];assert(!sv_pty_new(&s,&t,f));unsigned m=t.fd[f[0]].node,sl=t.fd[f[1]].node;struct vm_termios a={VM_TTY_FLAGS,127,21,4,0};assert(!sv_tty_setattr(&s,sl,&a));
 assert(sv_stream_write(&s,m,(const unsigned char*)"ab\177c",4)==4&&sv_stream_read(&s,sl,b,512)==-11);
 assert(sv_stream_write(&s,m,(const unsigned char*)"\rnext",5)==1);assert(sv_stream_read(&s,m,b,512)==8&&!memcmp(b,"ab\b \bc\r\n",8));assert(sv_stream_read(&s,sl,b,1)==1&&b[0]=='a');assert(sv_stream_read(&s,sl,b,512)==2&&!memcmp(b,"c\n",2));
 assert(sv_stream_write(&s,m,(const unsigned char*)"\004",1)==1&&sv_stream_read(&s,sl,b,512)==0&&sv_stream_read(&s,sl,b,512)==-11);
 assert(sv_stream_write(&s,m,(const unsigned char*)"partial\004",8)==8&&sv_stream_read(&s,sl,b,512)==7&&!memcmp(b,"partial",7));
 assert(sv_stream_read(&s,m,b,512)==7);assert(sv_stream_write(&s,sl,(const unsigned char*)"hi\n",3)==3&&sv_stream_read(&s,m,b,512)==4&&!memcmp(b,"hi\r\n",4));
 assert(sv_stream_write(&s,m,(const unsigned char*)"lost\025ok\n",8)==8&&sv_stream_read(&s,sl,b,512)==3&&!memcmp(b,"ok\n",3));assert(sv_stream_read(&s,m,b,512)==10);
 assert(sv_stream_write(&s,m,(const unsigned char*)"tail",4)==4);struct vm_termios raw={0,127,21,4,0};assert(sv_tty_setattr(&s,sl,&raw)==-16);sv_drop(&s,&t.fd[f[0]]);assert(sv_stream_read(&s,sl,b,512)==4&&!memcmp(b,"tail",4)&&sv_stream_read(&s,sl,b,512)==0);sv_drop(&s,&t.fd[f[1]]);
 puts("[TERMIOS] PASS canonical lines, erase/kill, EOF, backpressure, echo, CRLF and hangup");return 0;}
