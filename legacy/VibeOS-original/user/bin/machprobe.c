#include "../lib/vibe.h"
/* This diagnostic opts into preemption only during pure computation and
 * bounded IPC. No window/stdio callbacks or driver I/O in that interval. */
static char portstr[12];
static char *args[]={"/bin/machprobe","worker",portstr};
static uint64_t now(void) { uint64_t n; asm volatile("mrs %0, cntpct_el0":"=r"(n)); return n; }
static uint64_t freq(void) { uint64_t n; asm volatile("mrs %0, cntfrq_el0":"=r"(n)); return n; }
static uint32_t parse(const char *s) { uint32_t n=0; while(*s>='0'&&*s<='9') n=n*10u+(unsigned)(*s++-'0'); return n; }
static void decimal(uint32_t n) { char r[12]; unsigned i=0,j=0; do {r[i++]=(char)('0'+n%10);n/=10;}while(n); while(i)portstr[j++]=r[--i]; portstr[j]=0; }
static int wait_msg(kapi_t *k,uint32_t port,uint32_t *msg,uint32_t *from) {
    uint64_t start=now(), limit=3*freq();
    do { int r=k->mach_port_recv(port,msg,sizeof(*msg),from); if(r==4)return 0; if(r!=-2)return -1; } while(now()-start<limit);
    return -1;
}
int main(kapi_t *k,int argc,char **argv) {
    if(k->version<6||!k->mach_preempt_enable||!k->mach_port_create) { vibe_puts(k,"KAPI 6 required\n"); return 1; }
    uint32_t p=k->mach_port_create(); if(!p){vibe_puts(k,"Enable /etc/mach_probe and reboot first\n");return 1;}
    if(argc==3 && argv && argv[1] && argv[1][0]=='w') {
        uint32_t parent=parse(argv[2]), msg=0,from=0;
        if(k->mach_preempt_enable(1)<0)return 1;
        int ok=k->mach_port_send(parent,&p,4)==0 && wait_msg(k,p,&msg,&from)==0 && msg==0x12345678u && k->mach_preempt_count()>0;
        msg=ok?0x87654321u:0;
        k->mach_port_send(parent,&msg,4);
        k->mach_preempt_enable(0); k->mach_port_close(p); return ok?0:1;
    }
    decimal(p);
    int child=k->spawn_args("/bin/machprobe",3,args);
    if(child<=0){k->mach_port_close(p);vibe_puts(k,"spawn failed\n");return 1;}
    if(k->mach_preempt_enable(1)<0)return 1;
    uint32_t remote=0,from=0,reply=0,token=0x12345678u;
    int ok=wait_msg(k,p,&remote,&from)==0 && from==(uint32_t)child && remote && k->mach_preempt_count()>0 && k->mach_port_send(remote,&token,4)==0 && wait_msg(k,p,&reply,&from)==0 && from==(uint32_t)child && reply==0x87654321u;
    uint32_t switches=k->mach_preempt_count();
    k->mach_preempt_enable(0); k->mach_port_close(p);
    if(!ok) {k->kill_process(child);vibe_puts(k,"MACH FAIL: no verified preemptive IPC roundtrip\n");return 1;}
    vibe_puts(k,"MACH PASS: two tasks exchanged messages without yield; IRQ switches="); k->print_int((int)switches);vibe_puts(k,"\n");return 0;
}
