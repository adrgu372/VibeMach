#include "lib.h"
#include "abi/storage_limits.h"
#include "abi/file_calls.h"
#include "abi/process_calls.h"
#include "abi/task_control.h"
#include "abi/wifi_calls.h"
#include "argv.h"
#include "abi/vm_time.h"
#include "abi/network_calls.h"
#include "shell-text.h"
#include "abi/power_calls.h"
#include "abi/posix_calls.h"
#include "abi/unix_calls.h"
static void ls(const char *p){long f=open(p,1);if(f<0){result(f);return;}char b[64];long n;while((n=readdir(f,b,sizeof(b)))>0){print(b);print("\n");}result(n);close(f);}
static void stats(unsigned op){for(unsigned i=0;i<32;i++){long v=call(op,i,0,0);if(v<0)break;if(!v)continue;number(i+1);print(" ");number(v);print("\n");}}
static void write_file(char *arg,unsigned flags){char *text=arg;while(*text&&*text!=' ')text++;if(!*text){print("usage: write or append PATH TEXT\n");return;}*text++=0;long f=open(arg,flags);if(f<0){result(f);return;}long r=write(f,text,slen(text));if(r>=0){long z=fsync(f);if(z<0)r=z;}close(f);if(r<0)result(r);else{print("persisted bytes: ");number(r);print("\n");}}
static void stat_file(const char *path){
 struct vm_stat info;long r=call(VM_SYS_STAT,(uintptr_t)path,(uintptr_t)&info,0);if(r<0){result(r);return;}
 print("inode ");number((long)info.inode);print(" size ");number((long)info.size);print(" links ");number(info.links);
 print(" uid ");number(info.uid);print(" gid ");number(info.gid);print(" mtime ");number(info.mtime.seconds);print("\n");
}
static void wifi(char *action) {
    if(eq(action,"init")){
        print("Starting SDIO/CYW43...\n");
        long rc=call(VM_SYS_WIFI_INIT,0,0,0);
        if(rc<0)result(rc);else print("Wi-Fi ready. Use wifi scan or desktop Network.\n");
        return;
    }
    if(!*action||eq(action,"status")){
        static const char *states[] = {"unavailable", "idle", "joining", "associated"};
        struct vm_wifi_status status;
        long rc = call(VM_SYS_WIFI_STATUS, (uintptr_t)&status, 0, 0);
        if (rc) { result(rc); return; }
        print("Wi-Fi ");
        print(status.state < sizeof(states) / sizeof(states[0]) ? states[status.state] : "unknown");
        print("\n");
        if(status.state==VM_WIFI_UNAVAILABLE)print("Run sdio to initialize or check boot diagnostics.\n");
        return;
    }
    if(eq(action,"scan")){
        struct vm_wifi_scan scan;
        long rc = call(VM_SYS_WIFI_SCAN, (uintptr_t)&scan, 0, 0);
        if (rc) { result(rc); return; }
        for (unsigned i = 0; i < scan.count && i < VM_WIFI_SCAN_MAX; i++) {
            char ssid[33];
            unsigned j = 0;
            for (; j < sizeof(ssid) - 1 && scan.aps[i].ssid[j]; j++) {
                unsigned char c = (unsigned char)scan.aps[i].ssid[j];
                ssid[j] = c >= 32 && c <= 126 ? (char)c : '?';
            }
            ssid[j] = 0;
            print(ssid);
            print("  ");
            number(scan.aps[i].rssi);
            print(" dBm\n");
        }
        return;
    }
    if(eq(action,"leave")){ result(call(VM_SYS_WIFI_LEAVE, 0, 0, 0)); return; }
    if(action[0]=='j'&&action[1]=='o'&&action[2]=='i'&&action[3]=='n'&&(action[4]==' '||action[4]=='\t')){
        char *words[2];
        int argc=vm_split_words(action+5,words,2);
        struct vm_wifi_join join={0};
        unsigned ssid_len=argc>0?slen(words[0]):0;
        unsigned pass_len=argc==2?slen(words[1]):0;
        if(!ssid_len||ssid_len>=sizeof(join.ssid)||pass_len>=sizeof(join.passphrase)){
            print("usage: wifi join SSID [PASSPHRASE]\n");return;
        }
        for(unsigned i=0;i<ssid_len;i++)join.ssid[i]=words[0][i];
        for(unsigned i=0;i<pass_len;i++)join.passphrase[i]=words[1][i];
        long rc=call(VM_SYS_WIFI_JOIN,(uintptr_t)&join,0,0);
        if(rc<0)result(rc);else print("Wi-Fi join started; use wifi status and ip\n");
        return;
    }
    print("usage: wifi [init|status|scan|join SSID [PASS]|leave]\n");
}
static void create(char *arg){char *text=arg;while(*text&&*text!=' ')text++;if(*text)*text++=0;long r=call(52,(unsigned long)arg,(unsigned long)text,slen(text));if(r<0)result(r);else print("created and committed\n");}
static void md_cmd(unsigned op,char *arg){char *second=arg;while(*second&&*second!=' ')second++;if(*second)*second++=0;while(*second==' ')second++;long r;
 if(op==56||op==57||op==VM_SYS_LINK||op==VM_SYS_SYMLINK){if(!*second){print("usage: PATH DEST\n");return;}r=call(op,(uintptr_t)arg,(uintptr_t)second,0);}
 else if(op==58)r=call(op,(uintptr_t)arg,(uintptr_t)second,slen(second));
 else if(op==59){uint64_t n=0;if(!*second){print("usage: truncate PATH SIZE\n");return;}for(;*second;second++){if(*second<'0'||*second>'9'){result(-22);return;}unsigned digit=(unsigned)(*second-'0');if(n>(VM_EXT4_FILE_MAX-digit)/10){result(-27);return;}n=n*10+digit;}r=call(op,(uintptr_t)arg,n,0);}
 else r=call(op,(uintptr_t)arg,0,0);
 if(r<0)result(r);else print("committed\n");}
static void capture(const char *path){unsigned f[2];long r=call(60,(uintptr_t)f,0,0);if(r<0){result(r);return;}long h=call(61,(uintptr_t)path,f[1],0);close(f[1]);if(h<0){close(f[0]);result(h);return;}char b[128];while((r=read(f[0],b,sizeof(b)))>0)write(1,b,(unsigned)r);result(r);close(f[0]);long rc=wait(h);print("exit status ");number(rc);print("\n");}
static int sh_is_reg(const char *p){struct vm_stat st;long r=call(VM_SYS_STAT,(uintptr_t)p,(uintptr_t)&st,0);return !r&&((st.mode&0170000u)==0100000u);}
static int sh_has(const char *s,char c){for(;*s;s++)if(*s==c)return 1;return 0;}
static int sh_copy(char *d,unsigned cap,const char *s,unsigned n){if(n>=cap)return -36;for(unsigned i=0;i<n;i++)d[i]=s[i];d[n]=0;return 0;}
static int sh_join2(char *out,unsigned cap,const char *a,unsigned an,const char *b,unsigned bn){if(an+1+bn+1>cap)return -36;for(unsigned i=0;i<an;i++)out[i]=a[i];out[an]='/';for(unsigned i=0;i<bn;i++)out[an+1+i]=b[i];out[an+1+bn]=0;return 0;}
static int sh_resolve(const char *name,char out[64]){
    if(!name||!*name)return 0;
    if(sh_has(name,'/'))return sh_copy(out,64,name,slen(name))?0:sh_is_reg(out);
    unsigned nn=slen(name);if(nn>=40)return 0;
    static const char path[]="/bin:/sbin:/usr/bin:/disk:/disk/bin";
    const char *p=path;
    while(*p){const char *e=p;while(*e&&*e!=':')e++;unsigned dn=(unsigned)(e-p);char cand[64];
        if(dn&&!sh_join2(cand,sizeof(cand),p,dn,name,nn)&&sh_is_reg(cand)){sh_copy(out,64,cand,slen(cand));return 1;}
        if(!*e)break;p=e+1;}
    /* VibePkg active version: /disk/apps/NAME/ACTIVE/main, then scan versions. */
    char base[64],tmp[64];static const char pre[]="/disk/apps/";
    if(slen(pre)+nn>=sizeof(base))return 0;
    for(unsigned i=0;i<slen(pre);i++)base[i]=pre[i];for(unsigned i=0;i<nn;i++)base[slen(pre)+i]=name[i];base[slen(pre)+nn]=0;
    struct vm_stat st;if(call(VM_SYS_STAT,(uintptr_t)base,(uintptr_t)&st,0)||(st.mode&0170000u)!=0040000u)return 0;
    char act[64];if(!sh_join2(act,sizeof(act),base,slen(base),"active",6)){
        long f=open(act,1);if(f>=0){char v[17];long n;unsigned k=0;while(k<16&&(n=read((unsigned)f,v+k,16-k))>0)k+=(unsigned)n;close((unsigned)f);
            while(k&&(v[k-1]=='\n'||v[k-1]=='\r'||v[k-1]==' '||v[k-1]=='\t'))k--;v[k]=0;
            if(k&&!sh_join2(tmp,sizeof(tmp),base,slen(base),v,k)){
                char full[64];if(!sh_join2(full,sizeof(full),tmp,slen(tmp),"main",4)&&sh_is_reg(full)){
                    if(!sh_copy(out,64,full,slen(full)))return 1;}}}}
    long df=open(base,1);if(df>=0){char ent[64];long n;while((n=readdir((unsigned)df,ent,sizeof(ent)))>0){if(ent[0]=='.')continue;
            unsigned en=(unsigned)n;if(en>=sizeof(ent))en=(unsigned)slen(ent);
            if(sh_join2(tmp,sizeof(tmp),base,slen(base),ent,en))continue;
            struct vm_stat vst;if(call(VM_SYS_STAT,(uintptr_t)tmp,(uintptr_t)&vst,0)||(vst.mode&0170000u)!=0040000u)continue;
            char full[64];if(sh_join2(full,sizeof(full),tmp,slen(tmp),"main",4)||!sh_is_reg(full))continue;
            sh_copy(out,64,full,slen(full));close((unsigned)df);return 1;}
        close((unsigned)df);}
    return 0;
}
static unsigned sh_pack(char *b,unsigned at,unsigned cap,const char *s){while(*s&&at+1<cap)b[at++]=*s++;b[at]=0;return at;}
static long run_args(char *line){
    char buf[256];unsigned ln=slen(line);if(ln>=sizeof(buf))return -7;for(unsigned i=0;i<=ln;i++)buf[i]=line[i];
    char *argv[VM_ARG_MAX];int argc=vm_split_words(buf,argv,VM_ARG_MAX);if(argc<=0)return argc?argc:-22;
    char resolved[64];const char *path=argv[0];
    if(!sh_has(path,'/')){if(!sh_resolve(path,resolved))return -2;path=resolved;}
    struct vm_launch r={.argc=(unsigned)argc,.envc=4};
    for(int i=0;i<argc;i++)r.argv[i]=(uintptr_t)argv[i];
    if(path!=argv[0])r.argv[0]=(uintptr_t)path;
    static char envp0[64],envp1[16],envp2[16],envp3[16];
    sh_pack(envp0,0,sizeof(envp0),"PATH=/bin:/sbin:/usr/bin:/disk:/disk/bin");
    sh_pack(envp1,0,sizeof(envp1),"TERM=vt100");
    sh_pack(envp2,0,sizeof(envp2),"HOME=/disk");
    sh_pack(envp3,0,sizeof(envp3),"USER=root");
    r.envp[0]=(uintptr_t)envp0;r.envp[1]=(uintptr_t)envp1;r.envp[2]=(uintptr_t)envp2;r.envp[3]=(uintptr_t)envp3;
    return call(VM_SYS_SPAWN_ARGS,(uintptr_t)path,(uintptr_t)&r,UINT64_MAX);
}
static struct st_buffer text_buffers[2];
static int shell_load(const char *path,struct st_buffer *b){long fd=open(path,1);if(fd<0)return (int)fd;b->n=0;int rc=0;while(b->n<ST_CAP){long n=read((unsigned)fd,b->data+b->n,ST_CAP-b->n>128?128:ST_CAP-b->n);if(n<0){rc=(int)n;break;}if(!n)break;b->n+=(unsigned)n;}if(!rc&&b->n==ST_CAP){char extra;long n=read((unsigned)fd,&extra,1);if(n)rc=n<0?(int)n:-27;}long end=close((unsigned)fd);return rc?rc:(int)end;}
static int shell_filter_command(char *line){char *parts[ST_STAGES];int n=st_split(line,parts,0);if(n>1)return 1;if(n<0){for(const char *x=line;*x;x++)if(*x=='|')return 1;}const char *p=line;while(*p==' '||*p=='\t')p++;const char *names[]={"grep","head","tail","wc","sort","uniq","cut","tr"};for(unsigned i=0;i<8;i++){const char *a=names[i],*q=p;while(*a&&*a==*q){a++;q++;}if(!*a&&(!*q||*q==' '||*q=='\t'))return 1;}/* For non-filter legacy commands preserve literal text. */return 0;}
static void shell_text(char *line){struct st_buffer *out=0;int rc=st_run(line,text_buffers,&out,shell_load);if(rc){result(rc);return;}unsigned at=0;while(at<out->n){long n=write(1,out->data+at,out->n-at>128?128:out->n-at);if(n<=0){result(n?n:-5);return;}at+=(unsigned)n;}if(out->n&&out->data[out->n-1]!='\n')print("\n");}
static void shell_launch(char *line){long h=run_args(line);if(h<0)result(h);else{long rc=wait(h);print("exit status ");number(rc);print("\n");}}
static void print_ipv4(uint32_t ip){for(unsigned i=0;i<4;i++){if(i)print(".");number((ip>>(24-8*i))&255);}}
static void net_diag(int stats_only){if(stats_only){struct vm_net_stats st;long r=call(VM_SYS_NET_STATS,(uintptr_t)&st,0,0);if(r){result(r);return;}print("RX frames ");number(st.rx);print(" TX frames ");number(st.tx);print(" dropped ");number(st.dropped);print("\nUDP open ");number(st.udp_open);print(" TCP open ");number(st.tcp_open);print(" connecting ");number(st.tcp_connecting);print(" closing ");number(st.tcp_closing);print(" errors ");number(st.tcp_error);print("\n");return;}struct vm_net_info i;struct vm_dhcp_info d;long r=call(VM_SYS_NET_INFO,(uintptr_t)&i,0,0);if(r){result(r);return;}r=call(VM_SYS_DHCP_INFO,(uintptr_t)&d,0,0);print("eth0 IPv4 ");print_ipv4(i.address);print(" mask ");print_ipv4(i.netmask);print(" gateway ");print_ipv4(i.gateway);print("\n");if(r){result(r);return;}print(d.mode==VM_NET_DHCP?"DHCP lease":d.mode==VM_NET_STATIC?"Static QEMU NAT":"Unconfigured");static const char *names[]={"idle","discover","request","bound","failed","expired"};print("; DHCP ");print(d.state<6?names[d.state]:"unknown");print("; DNS ");print_ipv4(d.dns);if(d.mode==VM_NET_DHCP){print("; lease seconds left ");number(d.lease_seconds);}if(d.error){print("; error ");number(d.error);}print("\n");}
static void dhcp_cmd(const char *arg){if(eq(arg,"status")||!*arg){net_diag(0);return;}if(eq(arg,"static yes")){long r=call(VM_SYS_DHCP_STATIC,0,0,0);if(r)result(r);else print("Static QEMU NAT restored\n");return;}if(!eq(arg,"yes")){print("usage: dhcp [status|yes|static yes]\n");return;}long r=-11;for(unsigned i=0;i<100&&r==-11;i++){r=call(VM_SYS_DHCP_START,0,0,0);if(r==-11)sleep(2);}if(r){result(r);return;}print("DHCP acquisition started; use ip or dhcp status. Close network clients before reconfiguring.\n");}
/* One explicitly started child server; no implicit network exposure. */
static long ssh_child=-1;
static void ssh_poll(void){if(ssh_child<0)return;long r=call(VM_SYS_WAIT_NOHANG,ssh_child,0,0);if(r!=-11)ssh_child=-1;}
static void ssh_command(const char *cmd,const char *arg){ssh_poll();if(eq(cmd,"ssh-status")){print(ssh_child>=0?"SSH child running; check serial log for listening and fingerprint\n":"SSH child stopped\n");return;}if(eq(cmd,"ssh-off")){if(ssh_child<0){print("SSH child stopped\n");return;}long r=call(VM_SYS_KILL_CHILD,ssh_child,0,0);if(r<0&&r!=-3){result(r);return;}long h=ssh_child;ssh_child=-1;wait(h);print("SSH child stopped\n");return;}if(ssh_child>=0){print("SSH child already running\n");return;}if(*arg&&!eq(arg,"upload")){print("usage: ssh-on [upload]\n");return;}char launch[40]="/bin/sshd";if(*arg){const char *a=" --upload";unsigned k=slen(launch);for(unsigned i=0;i<=slen(a);i++)launch[k+i]=a[i];}long h=run_args(launch);if(h<0){result(h);return;}ssh_child=h;print("SSH child started; check serial log for listening and fingerprint\n");}
static int sh_words(char *arg,char **w,unsigned cap){char tmp[256];unsigned n=slen(arg);if(n>=sizeof(tmp))n=sizeof(tmp)-1;for(unsigned i=0;i<n;i++)tmp[i]=arg[i];tmp[n]=0;return vm_split_words(tmp,w,cap);}
static int sh_strcmp(const char*a,const char*b){while(*a&&*a==*b){a++;b++;}return (unsigned char)*a-(unsigned char)*b;}
static int sh_starts(const char*s,const char*p){while(*p&&*s==*p){s++;p++;}return !*p;}
static void sh_ls(char *arg){
    char *w[8];int ac=sh_words(arg,w,8);int long_fmt=0,all=0;const char *path=".";
    for(int i=0;i<ac;i++){if(w[i][0]=='-'&&w[i][1]){for(char *c=w[i]+1;*c;c++){if(*c=='l')long_fmt=1;else if(*c=='a')all=1;else{print("usage: ls [-la] [PATH]\n");return;}}}else path=w[i];}
    struct vm_stat pst;long ps=call(VM_SYS_STAT,(uintptr_t)path,(uintptr_t)&pst,0);
    if(!ps&&(pst.mode&0170000u)!=0040000u){
        if(!long_fmt){print(path);print("\n");return;}
        char m[11]="----------";m[0]=(pst.mode&0170000u)==0120000u?'l':(pst.mode&0170000u)==0040000u?'d':'-';
        static const char *perm="rwx";for(unsigned k=0;k<9;k++)if(pst.mode&(0400u>>k))m[1+k]=perm[k%3];m[10]=0;
        print(m);print(" ");number((long)pst.size);print(" ");print(path);print("\n");return;
    }
    long f=open(path,1);if(f<0){result(f);return;}
    static const char *perm2="rwx";char b[64];long n;
    while((n=readdir((unsigned)f,b,sizeof(b)))>0){
        if(b[0]=='.'&&(!all&&b[1]==0))continue;
        if(b[0]=='.'&&b[1]=='.'&&b[2]==0&&!all)continue;
        if(!long_fmt){print(b);print("\n");continue;}
        char full[64];if(slen(path)+slen(b)+2>=sizeof(full))continue;
        if(!sh_strcmp(path,"/")){full[0]='/';for(unsigned i=0;i<=slen(b);i++)full[1+i]=b[i];}
        else{unsigned pn=slen(path);for(unsigned i=0;i<pn;i++)full[i]=path[i];full[pn]='/';for(unsigned i=0;i<=slen(b);i++)full[pn+1+i]=b[i];}
        struct vm_stat st;if(call(VM_SYS_STAT,(uintptr_t)full,(uintptr_t)&st,0))continue;
        char m[11]="----------";m[0]=(st.mode&0170000u)==0040000u?'d':(st.mode&0170000u)==0120000u?'l':'-';
        for(unsigned k=0;k<9;k++)if(st.mode&(0400u>>k))m[1+k]=perm2[k%3];
        m[10]=0;print(m);print(" ");number((long)st.size);print(" ");print(b);print("\n");
    }
    result(n);close((unsigned)f);
}
static void sh_cat(char *arg){
    char *w[8];int ac=sh_words(arg,w,8);char b[256];
    if(ac<=0){long n;while((n=read(0,b,sizeof(b)))>0)write(1,b,(unsigned)n);if(n<0)result(n);return;}
    for(int i=0;i<ac;i++){long f=open(w[i],1);if(f<0){result(f);continue;}long n;while((n=read((unsigned)f,b,sizeof(b)))>0)write(1,b,(unsigned)n);if(n<0)result(n);close((unsigned)f);}
}
static unsigned sh_utoa(unsigned long long v,char *b,unsigned base){char t[32];unsigned n=0;if(!v){b[0]='0';b[1]=0;return 1;}while(v){unsigned d=(unsigned)(v%base);t[n++]=(char)(d<10?'0'+d:'a'+d-10);v/=base;}for(unsigned i=0;i<n;i++)b[i]=t[n-1-i];b[n]=0;return n;}
static void sh_date(unsigned long long sec){
    unsigned long long days=sec/86400,rem=sec%86400;unsigned h=(unsigned)(rem/3600),m=(unsigned)((rem%3600)/60),s=(unsigned)(rem%60);
    int z=(int)(days+719468);unsigned era=(z>=0?(unsigned)z:(unsigned)(z-146096))/146097;unsigned doe=(unsigned)z-(era*146097);unsigned yoe=(doe-doe/1460+doe/36524-doe/146096)/365;unsigned y=yoe+era*400;unsigned doy=doe-(365*yoe+yoe/4-yoe/100);unsigned mp=(5*doy+2)/153;unsigned d=doy-(153*mp+2)/5+1;unsigned mo=mp<10?mp+3:mp-9;y+=mo<=2;
    print("20");number((long)(y%100));print("-");if(mo<10)print("0");number(mo);print("-");if(d<10)print("0");number(d);print(" ");if(h<10)print("0");number(h);print(":");if(m<10)print("0");number(m);print(":");if(s<10)print("0");number(s);print(" UTC\n");
}
static int sh_octal(const char *s,unsigned *out){unsigned v=0;int any=0;for(;*s;s++){if(*s<'0'||*s>'7')return -1;v=v*8+(unsigned)(*s-'0');any=1;if(v>0777)return -1;}if(!any)return -1;*out=v;return 0;}
static int sh_symmode(const char *spec,unsigned old,unsigned *out){
    unsigned mode=old&0777;const char *p=spec;
    while(*p){unsigned who=0,explicit=0;while(*p=='u'||*p=='g'||*p=='o'||*p=='a'){explicit=1;if(*p=='u')who|=0700;else if(*p=='g')who|=0070;else if(*p=='o')who|=0007;else who|=0777;p++;}
        if(!explicit)who=0777;char op=*p++;if(op!='+'&&op!='-'&&op!='=')return -1;unsigned rwx=0;
        while(*p&&*p!=','){if(*p=='r')rwx|=4;else if(*p=='w')rwx|=2;else if(*p=='x')rwx|=1;else return -1;p++;}
        unsigned bits=((rwx<<6)|(rwx<<3)|rwx)&who;if(op=='+')mode|=bits;else if(op=='-')mode&=~bits;else mode=(mode&~who)|bits;
        if(*p==','){p++;if(!*p)return -1;}}
    *out=mode;return 0;
}
static void sh_chmod(char *arg){char *w[16];int ac=sh_words(arg,w,16);if(ac<2){print("usage: chmod MODE FILE...\n");return;}
    unsigned octv=0;int is_oct=!sh_octal(w[0],&octv);
    for(int i=1;i<ac;i++){unsigned mode=octv;if(!is_oct){struct vm_stat st;long r=call(VM_SYS_STAT,(uintptr_t)w[i],(uintptr_t)&st,0);if(r){result(r);continue;}if(sh_symmode(w[0],st.mode,&mode)){print("chmod: invalid mode\n");return;}}
        long r=call(VM_SYS_CHMOD,(uintptr_t)w[i],mode,0);if(r<0)result(r);}
}
static void sh_seq(char *arg){char *w[4];int ac=sh_words(arg,w,4);if(ac<1||ac>3){print("usage: seq [FIRST [STEP]] LAST\n");return;}
    long a=0,b=1,e=0;if(ac==1){e=0;for(char *p=w[0];*p;p++){if(*p<'0'||*p>'9'){print("seq: invalid number\n");return;}e=e*10+(*p-'0');}}
    else if(ac==2){a=0;for(char *p=w[0];*p;p++){if(*p<'0'||*p>'9'){print("seq: invalid number\n");return;}a=a*10+(*p-'0');}for(char *p=w[1];*p;p++){if(*p<'0'||*p>'9'){print("seq: invalid number\n");return;}e=e*10+(*p-'0');}}
    else{int neg=0;char *p=w[0];if(*p=='-'){neg=1;p++;}for(;*p;p++){if(*p<'0'||*p>'9'){print("seq: invalid number\n");return;}a=a*10+(*p-'0');}if(neg)a=-a;
        p=w[1];neg=0;if(*p=='-'){neg=1;p++;}for(;*p;p++){if(*p<'0'||*p>'9'){print("seq: invalid number\n");return;}b=b*10+(*p-'0');}if(neg)b=-b;
        p=w[2];neg=0;if(*p=='-'){neg=1;p++;}for(;*p;p++){if(*p<'0'||*p>'9'){print("seq: invalid number\n");return;}e=e*10+(*p-'0');}if(neg)e=-e;}
    if(b==0||(b>0&&a>e)||(b<0&&a<e))return;for(long v=a;;v+=b){if(b>0&&v>e)break;if(b<0&&v<e)break;number(v);print("\n");if(v>(1L<<60)||v<-(1L<<60))break;if(v+b==v)break;}
}
static void sh_basename(const char *p){if(!*p){print(".\n");return;}const char *e=p+slen(p);while(e>p+1&&e[-1]=='/')e--;const char *b=e;while(b>p&&b[-1]!='/')b--;unsigned n=(unsigned)(e-b);if(n){char out[64];if(n>=sizeof(out))n=sizeof(out)-1;for(unsigned i=0;i<n;i++)out[i]=b[i];out[n]=0;print(out);}else print("/");print("\n");}
static void sh_dirname(const char *p){const char *e=p+slen(p);while(e>p+1&&e[-1]=='/')e--;const char *b=e;while(b>p&&b[-1]!='/')b--;if(b==p){print(".\n");return;}while(b>p+1&&b[-1]=='/')b--;unsigned n=(unsigned)(b-p);char out[64];if(n>=sizeof(out))n=sizeof(out)-1;for(unsigned i=0;i<n;i++)out[i]=p[i];out[n]=0;print(out);print("\n");}
static void sh_printf(char *arg){char *w[16];int ac=sh_words(arg,w,16);if(ac<1)return;const char *fmt=w[0];int ai=1;for(;*fmt;fmt++){
        if(*fmt=='\\'&&fmt[1]){fmt++;if(*fmt=='n')print("\n");else if(*fmt=='t')print("\t");else if(*fmt=='\\')print("\\");else if(*fmt=='r')print("\r");else write(1,fmt,1);}
        else if(*fmt=='%'&&fmt[1]){fmt++;if(*fmt=='s'){if(ai<ac)print(w[ai++]);}else if(*fmt=='d'){if(ai<ac){long v=0;int neg=0;const char *p=w[ai++];if(*p=='-'){neg=1;p++;}for(;*p>='0'&&*p<='9';p++)v=v*10+(*p-'0');if(neg)v=-v;number(v);}}else if(*fmt=='%')print("%");else write(1,fmt,1);}
        else write(1,fmt,1);}
}
static void command(char *line){
    while(*line==' '||*line=='\t')line++;
    if(!*line)return;
    if(shell_filter_command(line)){shell_text(line);return;}
    char *arg=line;while(*arg&&*arg!=' '&&*arg!='\t')arg++;if(*arg){*arg++=0;while(*arg==' '||*arg=='\t')arg++;}
    if(eq(line,"help"))print("help ls cat echo printf ps free run cc tcc clear date sleep seq basename dirname which env printenv true false id whoami hostname chmod capture mount umount df lsblk stat write append create touch mkdir rmdir rm cp mv ln symlink readlink cd pwd put truncate sync sdio wifi scan leave grep head tail wc sort uniq cut tr find sha256sum cmp ip ifconfig netstat dhcp nslookup httpget pkg vpkg ssh-on ssh-off ssh-status uptime uname reboot shutdown desktop windowserver exit\n");
    else if(eq(line,"ls"))sh_ls(arg);
    else if(eq(line,"cat"))sh_cat(arg);
    else if(eq(line,"echo")){const char *p=arg;int nl=1;if(sh_starts(p,"-n")&&(p[2]==0||p[2]==' ')){nl=0;p+=2;while(*p==' ')p++;}print(p);if(nl)print("\n");}
    else if(eq(line,"printf"))sh_printf(arg);
    else if(eq(line,"clear")){print("\033[2J\033[H");}
    else if(eq(line,"reset")){print("\033[0m\033[2J\033[H");}
    else if(eq(line,"date")){struct vm_time t={0};long r=call(VM_SYS_CLOCK_GET,VM_CLOCK_REALTIME,(uintptr_t)&t,0);if(r)result(r);else sh_date(t.seconds);}
    else if(eq(line,"sleep")){if(!*arg){print("usage: sleep SECONDS\n");return;}unsigned ns=0,frac=0,digits=0;int dot=0;for(char *p=arg;*p;p++){if(*p=='.'&&!dot){dot=1;continue;}if(*p<'0'||*p>'9'){print("sleep: invalid number\n");return;}digits=1;if(!dot&&ns<100000000)ns=ns*10+(unsigned)(*p-'0');else if(dot&&frac<9){frac=frac*10+(unsigned)(*p-'0');ns+=0;}}
        unsigned long long total=(unsigned long long)ns*1000000000ULL;if(dot){unsigned mul=100000000;for(unsigned k=0;k<frac;k++)mul/=10; /* not used */ }
        if(!digits){print("sleep: invalid number\n");return;}if(frac){unsigned long long f=0,div=1;for(unsigned k=0;k<10&&div<=1000000000ULL;k++){f*=10;div*=10;} /* placeholder */}
        /* Simple parser: whole seconds plus up to 9 fractional digits. */
        unsigned long long whole=0,fraction=0;unsigned fd=0;int seen=0;for(char *p=arg;*p;p++){if(*p=='.'){seen=1;continue;}if(!seen)whole=whole*10+(unsigned)(*p-'0');else if(fd<9){fraction=fraction*10+(unsigned)(*p-'0');fd++;}}
        while(fd<9){fraction*=10;fd++;}total=whole*1000000000ULL+fraction;call(VM_SYS_NANOSLEEP,total,0,0);}
    else if(eq(line,"seq"))sh_seq(arg);
    else if(eq(line,"basename"))sh_basename(arg);
    else if(eq(line,"dirname"))sh_dirname(arg);
    else if(eq(line,"which")){char out[64];if(!*arg){print("usage: which COMMAND\n");return;}if(sh_resolve(arg,out)){print(out);print("\n");}else{print("which: not found: ");print(arg);print("\n");}}
    else if(eq(line,"env")||eq(line,"printenv")){if(eq(line,"env")){print("PATH=/bin:/sbin:/usr/bin:/disk:/disk/bin\nTERM=vt100\nHOME=/disk\nUSER=root\n");}else if(eq(arg,"PATH"))print("/bin:/sbin:/usr/bin:/disk:/disk/bin\n");else if(eq(arg,"TERM"))print("vt100\n");else if(eq(arg,"HOME"))print("/disk\n");else if(eq(arg,""))print("PATH=/bin:/sbin:/usr/bin:/disk:/disk/bin\nTERM=vt100\nHOME=/disk\nUSER=root\n");}
    else if(eq(line,"true")){}
    else if(eq(line,"false")){result(-1);}
    else if(eq(line,"id")){print("uid=1000 gid=1000(root)\n");}
    else if(eq(line,"whoami"))print("root\n");
    else if(eq(line,"hostname"))print("vibemach\n");
    else if(eq(line,"chmod"))sh_chmod(arg);
    else if(eq(line,"ps")){print("TID STATE\n");stats(47);}
    else if(eq(line,"free")){print("VM pool free bytes: ");number(call(48,0,0,0));print("\n");}
    else if(eq(line,"ssh-on")||eq(line,"ssh-off")||eq(line,"ssh-status"))ssh_command(line,arg);
    else if(eq(line,"run")){long h=run_args(arg);if(h<0)result(h);else{long rc=wait(h);print("exit status ");number(rc);print("\n");}}
    else if(eq(line,"cc")||eq(line,"tcc")){char cmd[128];const char *app="/usr/bin/cc";unsigned n=slen(app),m=slen(arg);if(n+m+2>sizeof(cmd))result(-7);else{for(unsigned j=0;j<n;j++)cmd[j]=app[j];cmd[n]=' ';for(unsigned j=0;j<=m;j++)cmd[n+1+j]=arg[j];shell_launch(cmd);}}
    else if(line[0]=='/'||(line[0]=='.'&&line[1]=='/')){char full[256];unsigned ln=slen(line),a2=slen(arg);if(ln+1+a2<sizeof(full)){for(unsigned i=0;i<ln;i++)full[i]=line[i];full[ln]=' ';for(unsigned i=0;i<=a2;i++)full[ln+1+i]=arg[i];shell_launch(full);}else result(-7);}
    else if(eq(line,"find")||eq(line,"sha256sum")||eq(line,"cmp")){char cmd[128];const char *prefix="/bin/vibeutils ";unsigned n=slen(prefix),k=slen(line),m=slen(arg);if(n+k+1+m>=sizeof(cmd))result(-7);else{for(unsigned j=0;j<n;j++)cmd[j]=prefix[j];for(unsigned j=0;j<k;j++)cmd[n+j]=line[j];cmd[n+k]=' ';for(unsigned j=0;j<=m;j++)cmd[n+k+1+j]=arg[j];shell_launch(cmd);}}
    else if(eq(line,"ip")||eq(line,"ifconfig"))net_diag(0);
    else if(eq(line,"netstat"))net_diag(1);
    else if(eq(line,"dhcp"))dhcp_cmd(arg);
    else if(eq(line,"nslookup")||eq(line,"httpget")||eq(line,"pkg")||eq(line,"vpkg")){char cmd[128];const char *prefix=(eq(line,"pkg")||eq(line,"vpkg"))?"/bin/vibepkg ":eq(line,"httpget")?"/bin/httpget ":"/bin/nslookup ";unsigned n=slen(prefix),m=slen(arg);if(n+m>=sizeof(cmd))result(-7);else{for(unsigned j=0;j<n;j++)cmd[j]=prefix[j];for(unsigned j=0;j<=m;j++)cmd[n+j]=arg[j];shell_launch(cmd);}}
    else if(eq(line,"capture"))capture(arg);
    else if(eq(line,"create")||eq(line,"touch"))create(arg);
    else if(eq(line,"mkdir"))md_cmd(53,arg);
    else if(eq(line,"rm"))md_cmd(54,arg);
    else if(eq(line,"rmdir"))md_cmd(55,arg);
    else if(eq(line,"cp"))md_cmd(56,arg);
    else if(eq(line,"mv"))md_cmd(57,arg);
    else if(eq(line,"ln"))md_cmd(VM_SYS_LINK,arg);
    else if(eq(line,"symlink"))md_cmd(VM_SYS_SYMLINK,arg);
    else if(eq(line,"readlink")){char b[64];long n=call(VM_SYS_READLINK,(uintptr_t)arg,(uintptr_t)b,sizeof(b)-1);if(n<0)result(n);else{b[n]=0;print(b);print("\n");}}
    else if(eq(line,"cd"))result(call(VM_SYS_CHDIR,(uintptr_t)(*arg?arg:"/"),0,0));
    else if(eq(line,"pwd")){char b[64];long n=call(VM_SYS_GETCWD,(uintptr_t)b,sizeof(b),0);if(n<0)result(n);else{print(b);print("\n");}}
    else if(eq(line,"put"))md_cmd(58,arg);
    else if(eq(line,"truncate"))md_cmd(59,arg);
    else if(eq(line,"write"))write_file(arg,VM_O_WRITE);
    else if(eq(line,"append"))write_file(arg,VM_O_WRITE|VM_O_APPEND);
    else if(eq(line,"stat"))stat_file(arg);
    else if(eq(line,"reboot")||eq(line,"shutdown")){if(!eq(arg,"yes"))print("Confirm: reboot yes or shutdown yes\n");else result(call(VM_SYS_POWER,eq(line,"reboot")?VM_POWER_REBOOT:VM_POWER_OFF,VM_POWER_CONFIRM,0));}
    else if(eq(line,"sync")){long r=sync();if(r<0)result(r);else print("sync OK\n");}
    else if(eq(line,"umount")){long r=call(VM_SYS_MOUNT_DISK,VM_DISK_UNMOUNT,0,0);if(r<0)result(r);else print("/disk unmounted\n");}
    else if(eq(line,"mount")){if(*arg){if(!eq(arg,"ro")&&!eq(arg,"rw")){print("usage: mount [ro|rw]\n");return;}long r=call(VM_SYS_MOUNT_DISK,eq(arg,"ro")?VM_DISK_READ_ONLY:VM_DISK_READ_WRITE,0,0);if(r<0)result(r);else print("/disk mounted\n");return;}print("initramfs / ro\ndevfs /dev\n");if(call(49,12,0,0))print("ext4 /disk restricted JBD2 metadata + fixed-file rw\n");else if(call(49,0,0,0))print(call(49,8,0,0)?"ext4 /disk ro + fixed-file rw\n":"ext4 /disk ro\n");}
    else if(eq(line,"lsblk")){if(call(49,1,0,0)>0){print("vda sectors: ");number(call(49,1,0,0));if(call(49,0,0,0)){print(" partition type: ");number(call(49,6,0,0));}else print(" unmounted");print("\n");}else print("no block device\n");}
    else if(eq(line,"df")){if(call(49,0,0,0)){print("/disk total bytes: ");number(call(49,2,0,0)*call(49,3,0,0));print(" free bytes: ");number(call(49,2,0,0)*call(49,7,0,0));print(" cache hits: ");number(call(49,4,0,0));print(" misses: ");number(call(49,5,0,0));print("\n");}else print("no disk mounted\n");}
    else if(eq(line,"sdio"))wifi("init");
    else if(eq(line,"scan"))wifi("scan");
    else if(eq(line,"leave"))wifi("leave");
    else if(eq(line,"wifi"))wifi(arg);
    else if(eq(line,"uname"))print("VibeMach ARM64 " VM_VERSION "\n");
    else if(eq(line,"uptime")){struct vm_time t;long r=call(VM_SYS_CLOCK_GET,VM_CLOCK_MONOTONIC,(uintptr_t)&t,0);if(r)result(r);else{number((long)t.seconds);print(" seconds\n");}}
    else if(eq(line,"desktop")){char app[]="/bin/desktop";shell_launch(app);}
    else if(eq(line,"windowserver")){char app[]="/sbin/windowserver";shell_launch(app);}
    else if(eq(line,"exit")){if(ssh_child>=0)ssh_command("ssh-off","");exit(0);}
    else{
        /* PATH and VibePkg active package lookup. */
        char full[256];unsigned ln=slen(line),an=slen(arg);if(ln+1+an<sizeof(full)){for(unsigned i=0;i<ln;i++)full[i]=line[i];full[ln]= an?' ':0;if(an){for(unsigned i=0;i<=an;i++)full[ln+1+i]=arg[i];}long h=run_args(full);if(h>=0){long rc=wait(h);print("exit status ");number(rc);print("\n");}
            else {char out[64];(void)out;print("command not found: ");print(line);print("\n");}}
    }
}
void _start(void){
    unsigned tty_echo=0;
    struct vm_termios pt;
    if(!call(VM_SYS_TTY_GETATTR,0,(uintptr_t)&pt,0))tty_echo=!!(pt.flags&VM_TTY_ECHO);
    char line[256];unsigned n=0,cr=0;
    print("VibeMach native shell; type help\nvm> ");
    for(;;){
        char c;long r=read(0,&c,1);
        if(r==-11){call(VM_SYS_NANOSLEEP,10000000ULL,0,0);continue;}
        if(r==0){if(n){line[n]=0;print("\n");command(line);n=0;}exit(0);}
        if(r<0)exit(0);
        if(c=='\n'&&cr){cr=0;continue;}
        cr=c=='\r';
        if(c=='\r'||c=='\n'){
            if(!tty_echo)print("\n");
            line[n]=0;n=0;command(line);print("vm> ");
        }else if(c==8||c==127){
            if(!tty_echo&&n){n--;print("\b \b");}
        }else if(c>=32&&c<=126&&n<sizeof(line)-1){
            line[n++]=c;if(!tty_echo)write(1,&c,1);
        }else if(c==4){if(!n)exit(0);}
    }
}
