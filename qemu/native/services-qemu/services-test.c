#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "services.h"
#include "apps/stream.h"
/* Force short writes: fill the ring, drain 137 bytes, then fill it again. */
static unsigned stream_test(int fixed){
 struct sv_pipe p={.readers=1,.writers=1};unsigned char in[STREAM_CHUNK],out[137];unsigned sent=0,got=0,shorts=0;
 while(sent<STREAM_BYTES){
  unsigned n=fixed?stream_chunk(sent):STREAM_CHUNK;
  for(unsigned j=0;j<n;j++)in[j]=(unsigned char)((sent+j)%251);
  int r=sv_pipe_write(&p,in,n);
  if(r==-11){r=sv_pipe_read(&p,out,sizeof(out));assert(r>0);for(int j=0;j<r;j++)assert(out[j]==(unsigned char)(got++%251));continue;}
  assert(r>0&&(unsigned)r<=n);if((unsigned)r<n)shorts++;sent+=(unsigned)r;
 }
 p.writers=0;int r;while((r=sv_pipe_read(&p,out,sizeof(out)))>0)for(int j=0;j<r;j++)assert(out[j]==(unsigned char)(got++%251));
 assert(!r&&got==sent&&shorts);return got;
}
int main(void){
 unsigned before=stream_test(0),after=stream_test(1);assert(before>STREAM_BYTES&&after==STREAM_BYTES);printf("[HOST] PASS partial-write regression: old=%u fixed=%u expected=%u\n",before,after,STREAM_BYTES);
 struct sv_state s={0};struct vf_table a={0},b={0};unsigned f[2];unsigned char in[SV_CAP],out[SV_CAP];for(unsigned j=0;j<SV_CAP;j++)in[j]=(unsigned char)j;
 assert(!sv_pipe_new(&s,&a,f));struct sv_pipe *p=sv_pipe_get(&s,a.fd[f[0]].node);assert(p&&sv_pipe_read(p,out,1)==-11);assert(!sv_dup_writer(&s,&a.fd[f[1]],&b.fd[1]));sv_drop(&s,&a.fd[f[1]]);assert(p->writers==1);
 for(unsigned j=0;j<10000;j++){assert(sv_pipe_write(p,in,SV_CAP)==SV_CAP);assert(sv_pipe_write(p,in,1)==-11);assert(sv_pipe_read(p,out,137)==137&&!memcmp(out,in,137));assert(sv_pipe_write(p,in,137)==137);assert(sv_pipe_read(p,out,SV_CAP)==SV_CAP&&!memcmp(out,in+137,SV_CAP-137)&&!memcmp(out+SV_CAP-137,in,137));}
 sv_proc_close(&s,&b,2);assert(sv_pipe_read(p,out,1)==0);sv_proc_close(&s,&a,1);assert(!p->readers&&!p->writers&&!p->count);assert(!sv_pipe_new(&s,&a,f));p=sv_pipe_get(&s,a.fd[f[0]].node);sv_drop(&s,&a.fd[f[0]]);assert(sv_pipe_write(p,in,1)==-32);sv_drop(&s,&a.fd[f[1]]);
 int64_t h=sv_port_new(&s,1);uint64_t value;
 assert(h>0&&sv_port_send(&s,2,h,1)==-3&&sv_port_grant(&s,2,2,h)==-3);
 int64_t alias=sv_port_grant(&s,1,2,h);
 assert(alias>0&&sv_port_recv(&s,2,alias,&value)==-13&&sv_port_destroy(&s,2,alias)==-13);
 assert(sv_port_recv(&s,1,h,&value)==-11);
 for(unsigned k=0;k<10000;k++){for(unsigned j=0;j<SV_QUEUE;j++)assert(!sv_port_send(&s,2,alias,j));assert(sv_port_send(&s,2,alias,0)==-11);for(unsigned j=0;j<SV_QUEUE;j++)assert(!sv_port_recv(&s,1,h,&value)&&value==j);}
 sv_proc_close(&s,&b,2);assert(sv_port_send(&s,2,alias,1)==-3);
 sv_proc_close(&s,&a,1);assert(sv_port_send(&s,1,h,1)==-3);
 int64_t h2=sv_port_new(&s,1);assert(h2>0&&h2!=h&&sv_port_destroy(&s,1,h)==-3);assert(!sv_port_destroy(&s,1,h2));
 for(unsigned j=0;j<SV_PORTS;j++)assert(sv_port_new(&s,1)>0);assert(sv_port_new(&s,1)==-28);sv_proc_close(&s,&a,1);assert(sv_port_new(&s,1)>0);
 puts("[HOST] PASS 10000 ring wraparound cycles, 80000 IPC messages, descriptor cleanup, rights, generations, exhaustion");return 0;
}
