#include "../lib/vibe.h"
static unsigned parse(const char *s){unsigned v=0;while(*s>='0'&&*s<='9')v=v*10u+(unsigned)(*s++-'0');return v;}
static void decimal(char *s,unsigned n){char r[12];unsigned i=0;do{r[i++]=(char)('0'+n%10);n/=10;}while(n);while(i)*s++=r[--i];*s=0;}
int main(kapi_t *k,int argc,char **argv){
 if(k->version<7||!k->mach_port_recv_wait||!k->mach_sleep_ticks)return 1;
 if(argc==3&&!strcmp(argv[1],"worker")){
    uint32_t token=0x5a17u;
    if(k->mach_sleep_ticks(10)<0)return 1;
    return k->mach_port_send(parse(argv[2]),&token,4)!=0;
 }
 uint32_t p=k->mach_port_create();if(!p){vibe_puts(k,"Enable mach_probe first\n");return 1;}
 char txt[12];decimal(txt,p);char *args[]={"/bin/machwait","worker",txt};
 int pid=k->spawn_args("/bin/machwait",3,args);
 if(pid<=0){k->mach_port_close(p);return 1;}
 uint32_t token=0,from=0;
 int rc=k->mach_port_recv_wait(p,&token,4,&from,500);
 unsigned long start=k->get_uptime_ticks();
 int timeout=k->mach_port_recv_wait(p,&token,4,&from,10);
 unsigned long elapsed=k->get_uptime_ticks()-start;
 int ok=rc==4&&token==0x5a17u&&from==(uint32_t)pid&&timeout==-4&&elapsed>=10;
 k->mach_port_close(p);
 if(!ok){vibe_puts(k,"MACHWAIT FAIL\n");return 1;}
 vibe_puts(k,"MACHWAIT PASS: blocking IPC, wake and timeout\n");
 for(unsigned i=0;i<16;i++){uint32_t id;unsigned prio;uint64_t ticks;
  if(k->mach_task_stats(i,&id,&prio,&ticks)==1){vibe_puts(k,"PID ");vibe_print_uint(k,id);vibe_puts(k," priority ");vibe_print_uint(k,prio);vibe_puts(k," ticks ");vibe_print_uint(k,(unsigned)ticks);vibe_puts(k,"\n");}}
 return 0;
}
