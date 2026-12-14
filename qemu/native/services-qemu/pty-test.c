#include <assert.h>
#include <string.h>
#include <stdio.h>
#include "services.h"
int main(void){
 struct sv_state s={0};struct vf_table a={0},b={0};unsigned f[2];unsigned char in[SV_CAP],out[SV_CAP];for(unsigned j=0;j<SV_CAP;j++)in[j]=(unsigned char)j;
 assert(!sv_pty_new(&s,&a,f));unsigned master=a.fd[f[0]].node,slave=a.fd[f[1]].node;assert(sv_pty_side(master)==0&&sv_pty_side(slave)==1&&sv_isstream(master)&&!sv_ispipe(master));
 assert(!sv_pty_dup(&s,&a.fd[f[1]],&b.fd[0],VF_READ));assert(!sv_pty_dup(&s,&a.fd[f[1]],&b.fd[1],VF_WRITE));assert(!sv_pty_dup(&s,&a.fd[f[1]],&b.fd[2],VF_WRITE));sv_drop(&s,&a.fd[f[1]]);
 struct vm_winsize size;assert(!sv_tty_getsize(&s,master,&size)&&size.rows==24&&size.cols==80);size=(struct vm_winsize){40,120,0,0};assert(!sv_tty_setsize(&s,master,&size)&&!sv_tty_getsize(&s,slave,&size)&&size.rows==40&&size.cols==120);size.cols=0;assert(sv_tty_setsize(&s,slave,&size)==-22);
 assert(sv_stream_read(&s,master,out,1)==-11&&sv_stream_read(&s,slave,out,1)==-11);
 for(unsigned k=0;k<10000;k++)for(unsigned side=0;side<2;side++){
    unsigned src=side?master:slave,dst=side?slave:master;
    assert(sv_stream_write(&s,src,in,SV_CAP)==SV_CAP&&sv_stream_write(&s,src,in,1)==-11);
    assert(sv_stream_read(&s,dst,out,137)==137&&!memcmp(in,out,137));assert(sv_stream_write(&s,src,in,SV_CAP)==137);
    assert(sv_stream_read(&s,dst,out,SV_CAP)==SV_CAP&&!memcmp(in+137,out,SV_CAP-137)&&!memcmp(in,out+SV_CAP-137,137));
 }
 assert(sv_stream_write(&s,slave,in,7)==7);sv_proc_close(&s,&b,2);assert(sv_stream_read(&s,master,out,SV_CAP)==7&&!memcmp(in,out,7));assert(sv_stream_read(&s,master,out,1)==0&&sv_stream_write(&s,master,in,1)==-32);sv_proc_close(&s,&a,1);
 for(unsigned j=0;j<SV_PTYS;j++)assert(!sv_pty_new(&s,&a,f));assert(sv_pty_new(&s,&a,f)==-28);sv_proc_close(&s,&a,1);assert(!sv_pty_new(&s,&a,f));sv_proc_close(&s,&a,1);
 for(unsigned j=0;j<SV_PTYS;j++)assert(!s.ptys[j].refs[0]&&!s.ptys[j].refs[1]);
 puts("[PTY] PASS 20000 duplex ring cycles, short writes, EOF/EPIPE, descriptor refs, exhaustion and reuse");return 0;
}
