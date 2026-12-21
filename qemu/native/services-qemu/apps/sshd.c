/* VibeMach QEMU SSH development server. Port of VibePi SSH transport. Experimental, single trusted administrator.
 * Protocol: RFC4252/4253/4254/8731, OpenSSH chacha20-poly1305.
 * EL0 native SDK adapter: diagnostic commands and confined SFTP v3 subset. No audit. */
#include "vibe/libc.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "ssh-sha256.h"

#define HOSTFILE "/disk/ssh-hostseed"
#define AUTHFILE "/disk/ssh-authorized"
#define WIN 8192u
#define MAX_FILE (64u*1024u)
static const char banner[]="SSH-2.0-VibeMach_sshd_0.3.4";
static const char hostalg[]="ssh-ed25519";
static long listener=-1,sock=-1;
static char host_fingerprint[64];
static uint8_t incoming[35000], out[35000], hostblob[51], hostsk[64], authorized[51];
static uint8_t inkey[64], outkey[64], sessionid[32];
static uint32_t seqin, seqout, inlen, peer, peerwin, peermax;
static unsigned long bytesin, bytesout;
static int incrypt,outcrypt, mode, channel, pty;
static int once,allow_upload;
/* Background daemon must not consume global keyboard or desktop stdio. */
static void server_log(const char *s){vibe_printf("%s",s);}
static unsigned slen(const char *s){return (unsigned)strlen(s);}
static void put32(uint8_t *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static uint32_t get32(const uint8_t *p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static void put64(uint8_t *p,uint64_t v){put32(p,(uint32_t)(v>>32));put32(p+4,(uint32_t)v);}
static unsigned addstr(uint8_t *p,const void *s,unsigned n){put32(p,n);memcpy(p+4,s,n);return n+4;}
static unsigned addname(uint8_t *p,const char *s){return addstr(p,s,slen(s));}
static int same(const void *a,const void *b,unsigned n){const uint8_t *x=a,*y=b;unsigned d=0;while(n--)d|=*x++^*y++;return !d;}
static uint64_t now_ms(void){struct vm_time t;if(vibe_clock_get(VM_CLOCK_MONOTONIC,&t))return UINT64_MAX;return t.seconds*1000+t.nanoseconds/1000000;}
static int ssh_random(void *dst,unsigned len){uint8_t *p=dst;unsigned waits=0;while(len){long n=vibe_getrandom(p,len>64?64:len);if(n>0){p+=n;len-=(unsigned)n;waits=0;}else if(n<0&&vibe_errno!=11)return -1;else if(++waits>=500)return -1;else vibe_nanosleep(10000000);}return 0;}
static int transfer(uint8_t *p,unsigned n,int send,unsigned timeout){uint64_t start=now_ms();if(start==UINT64_MAX)return 0;while(n){unsigned chunk=n>VM_TCP_IO_MAX?VM_TCP_IO_MAX:n;long x=send?vibe_tcp_write(sock,p,chunk):vibe_tcp_read(sock,p,chunk);if(x>0){p+=x;n-=(unsigned)x;start=now_ms();}else if(x==0||vibe_errno!=11)return 0;else{uint64_t now=now_ms();if(now==UINT64_MAX||now-start>=timeout)return 0;vibe_nanosleep(10000000);}}return 1;}
static void nonce(uint8_t n[8],uint32_t seq){put64(n,seq);}
static int packet(void){
    uint8_t no[8],len[4],poly[32],tag[16];unsigned n;
    if(seqin>=1000000||bytesin>=512UL*1024*1024)return -1;
    if(!transfer(incoming,4,0,incrypt?30000:2000))return -1;
    if(incrypt){nonce(no,seqin);crypto_chacha20_djb(len,incoming,4,inkey+32,no,0);n=get32(len);
        if(n<8||n>sizeof(incoming)-20||n%8)return -1;
        if(!transfer(incoming+4,n+16,0,2000))return -1;
        crypto_chacha20_djb(poly,0,32,inkey,no,0);crypto_poly1305(tag,incoming,n+4,poly);crypto_wipe(poly,32);
        if(crypto_verify16(tag,incoming+n+4))return -1;
        crypto_chacha20_djb(incoming+4,incoming+4,n,inkey,no,1);memcpy(incoming,len,4);
    }else{n=get32(incoming);if(n<12||n>sizeof(incoming)-4||(n+4)%8)return -1;if(!transfer(incoming+4,n,0,2000))return -1;}
    seqin++;bytesin+=n+4;unsigned pad=incoming[4];if(pad<4||pad+2>n)return -1;inlen=n-pad-1;return incoming[5];
}
static int send_packet(unsigned n){
    unsigned pad=8-(n+(outcrypt?1:5))%8;if(pad<4)pad+=8;unsigned size=n+5+pad;
    if(seqout>=1000000||bytesout>=512UL*1024*1024||size+16>sizeof(out)||ssh_random(out+5+n,pad))return 0;
    put32(out,n+pad+1);out[4]=pad;
    if(outcrypt){uint8_t no[8],poly[32];nonce(no,seqout);crypto_chacha20_djb(poly,0,32,outkey,no,0);crypto_chacha20_djb(out,out,4,outkey+32,no,0);crypto_chacha20_djb(out+4,out+4,size-4,outkey,no,1);crypto_poly1305(out+size,out,size,poly);crypto_wipe(poly,32);size+=16;}
    if(!transfer(out,size,1,2000))return 0;seqout++;bytesout+=size;return 1;
}
static int simple(unsigned msg){out[5]=msg;return send_packet(1);}
static void hashstr(ssh_sha256 *h,const void *p,unsigned n){uint8_t b[4];put32(b,n);sh_update(h,b,4);sh_update(h,p,n);}
static void hashmp(ssh_sha256 *h,const uint8_t k[32]){unsigned i=0;while(i<32&&!k[i])i++;uint8_t b[37];unsigned n=32-i,extra=n&&(k[i]&128);put32(b,n+extra);if(extra)b[4]=0;memcpy(b+4+extra,k+i,n);sh_update(h,b,4+extra+n);crypto_wipe(b,sizeof(b));}
static void derive(uint8_t key[64],const uint8_t shared[32],const uint8_t hash[32],uint8_t letter){ssh_sha256 h;sh_init(&h);hashmp(&h,shared);sh_update(&h,hash,32);sh_update(&h,&letter,1);sh_update(&h,hash,32);sh_final(&h,key);sh_init(&h);hashmp(&h,shared);sh_update(&h,hash,32);sh_update(&h,key,32);sh_final(&h,key+32);}
static void fingerprint(void){static const char b64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";uint8_t hash[32];char text[44];ssh_sha256 h;sh_init(&h);sh_update(&h,hostblob,sizeof(hostblob));sh_final(&h,hash);unsigned acc=0,bits=0,j=0;for(unsigned i=0;i<32;i++){acc=(acc<<8)|hash[i];bits+=8;while(bits>=6){bits-=6;text[j++]=b64[(acc>>bits)&63];}}if(bits)text[j++]=b64[(acc<<(6-bits))&63];text[j]=0;vibe_snprintf(host_fingerprint,sizeof(host_fingerprint),"SHA256:%s",text);server_log("Host fingerprint: ");server_log(host_fingerprint);server_log("\n");}
static int selftest(void){static const uint8_t expected[32]={0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};uint8_t hash[32];ssh_sha256 h;sh_init(&h);sh_update(&h,"abc",3);sh_final(&h,hash);return !crypto_verify32(hash,expected);}
/* Bounded reader for all untrusted message fields. */
typedef struct {const uint8_t *p;unsigned n;int bad;} reader;
static unsigned r8(reader *r){if(!r->n){r->bad=1;return 0;}r->n--;return *r->p++;}
static uint32_t r32(reader *r){if(r->n<4){r->bad=1;return 0;}uint32_t v=get32(r->p);r->p+=4;r->n-=4;return v;}
static uint64_t r64(reader *r){uint64_t hi=r32(r);return (hi<<32)|r32(r);}
static const uint8_t *rs(reader *r,unsigned *n){*n=r32(r);if(r->bad||*n>r->n){r->bad=1;*n=0;return (const uint8_t*)"";}const uint8_t *p=r->p;r->p+=*n;r->n-=*n;return p;}
static int eq(const uint8_t *p,unsigned n,const char *s){return n==slen(s)&&same(p,s,n);}
static int rn(reader *r,const char *s){unsigned n;const uint8_t *p=rs(r,&n);return !r->bad&&eq(p,n,s);}
static int done(reader *r){return !r->bad&&!r->n;}
static int kex(const char *client,unsigned clen){
    ssh_sha256 h;uint8_t serverinit[512],qclient[32],qserver[32],ephemeral[32],shared[32],hash[32],sig[64],sigblob[83];unsigned n=0,serverlen;int ok=0;static const uint8_t zero[32]={0};
    const char *names[]={"curve25519-sha256","ssh-ed25519","chacha20-poly1305@openssh.com","chacha20-poly1305@openssh.com","hmac-sha2-256","hmac-sha2-256","none","none","",""};
    out[5+n++]=20;if(ssh_random(out+5+n,16))goto end;n+=16;
    for(unsigned i=0;i<10;i++)n+=addname(out+5+n,names[i]);memset(out+5+n,0,5);n+=5;memcpy(serverinit,out+5,n);serverlen=n;
    if(!send_packet(n)||packet()!=20||inlen<22)goto end;
    /* This prototype only supports first_kex_packet_follows=false. */
    reader r={incoming+22,inlen-17,0};for(unsigned i=0;i<10;i++){unsigned l;rs(&r,&l);}unsigned follows=r8(&r);uint32_t reserved=r32(&r);if(!done(&r)||follows||reserved)goto end;
    sh_init(&h);hashstr(&h,client,clen);hashstr(&h,banner,slen(banner));hashstr(&h,incoming+5,inlen);hashstr(&h,serverinit,serverlen);hashstr(&h,hostblob,sizeof(hostblob));
    if(packet()!=30||inlen!=37||get32(incoming+6)!=32)goto end;memcpy(qclient,incoming+10,32);
    if(ssh_random(ephemeral,32))goto end;crypto_x25519_public_key(qserver,ephemeral);crypto_x25519(shared,ephemeral,qclient);crypto_wipe(ephemeral,32);if(!crypto_verify32(shared,zero))goto end;
    hashstr(&h,qclient,32);hashstr(&h,qserver,32);hashmp(&h,shared);sh_final(&h,hash);memcpy(sessionid,hash,32);derive(inkey,shared,hash,'C');derive(outkey,shared,hash,'D');
    crypto_ed25519_sign(sig,hostsk,hash,32);n=addname(sigblob,hostalg);n+=addstr(sigblob+n,sig,64);unsigned sn=n;n=0;out[5+n++]=31;n+=addstr(out+5+n,hostblob,sizeof(hostblob));n+=addstr(out+5+n,qserver,32);n+=addstr(out+5+n,sigblob,sn);
    if(!send_packet(n)||!simple(21))goto end;outcrypt=1;
    if(packet()!=21||inlen!=1)goto end;incrypt=1;ok=1;server_log("SSH: encrypted transport established.\n");
end:crypto_wipe(ephemeral,32);crypto_wipe(shared,32);crypto_wipe(hash,32);crypto_wipe(&h,sizeof(h));return ok;
}
static int authfail(void){out[5]=51;unsigned n=1+addname(out+6,"publickey");out[5+n++]=0;return send_packet(n);}
static int authenticate(void){
    int type=packet();if(type!=5)return 0;reader r={incoming+6,inlen-1,0};if(!rn(&r,"ssh-userauth")||!done(&r))return 0;out[5]=6;if(!send_packet(1+addname(out+6,"ssh-userauth")))return 0;
    for(unsigned tries=0;tries<8;tries++){
        type=packet();if(type==2||type==4)continue;if(type!=50)return 0;
        reader a={incoming+6,inlen-1,0};int user=rn(&a,"root"),svc=rn(&a,"ssh-connection"),method=rn(&a,"publickey");
        if(!a.bad&&user&&svc&&method){unsigned signedflag=r8(&a);int alg=rn(&a,hostalg);unsigned kn;const uint8_t *kb=rs(&a,&kn);if(!a.bad&&signedflag<=1&&alg&&kn==sizeof(authorized)&&same(kb,authorized,kn)){
            if(!signedflag&&done(&a)){out[5]=60;unsigned n=1+addname(out+6,hostalg);n+=addstr(out+5+n,authorized,sizeof(authorized));if(!send_packet(n))return 0;continue;}
            if(signedflag){unsigned prefix=inlen-a.n,sn;const uint8_t *sb=rs(&a,&sn);reader sig={sb,sn,0};int sa=rn(&sig,hostalg);unsigned z;const uint8_t *signature=rs(&sig,&z);uint8_t message[512];
                if(done(&a)&&sa&&done(&sig)&&z==64&&prefix<=sizeof(message)-36){unsigned m=addstr(message,sessionid,32);memcpy(message+m,incoming+5,prefix);if(!crypto_ed25519_check(signature,authorized+19,message,m+prefix)){crypto_wipe(message,sizeof(message));if(!simple(52))return 0;server_log("SSH: root key authenticated.\n");return 1;}crypto_wipe(message,sizeof(message));}
            }
        }}if(!authfail())return 0;
    }return 0;
}
static int readfile(const char *path,uint8_t *buf,unsigned cap){struct vm_stat st;if(vibe_lstat(path,&st)||(st.mode&0170000)!=0100000||st.links!=1||st.size>cap)return -1;long f=vibe_open(path,VM_O_READ);if(f<0)return -1;unsigned at=0;while(at<st.size){long n=vibe_read((unsigned)f,buf+at,st.size-at);if(n<=0){vibe_close((unsigned)f);return -1;}at+=(unsigned)n;}uint8_t extra;long end=vibe_read((unsigned)f,&extra,1);vibe_close((unsigned)f);return end==0?(int)at:-1;}
static int b64value(unsigned c){if(c>='A'&&c<='Z')return c-'A';if(c>='a'&&c<='z')return c-'a'+26;if(c>='0'&&c<='9')return c-'0'+52;if(c=='+')return 62;if(c=='/')return 63;return -1;}
static int load_authorized(void){uint8_t text[512];int n=readfile(AUTHFILE,text,sizeof(text));static const char prefix[]="ssh-ed25519 ";if(n<80||!same(text,prefix,sizeof(prefix)-1))return 0;unsigned j=0,acc=0,bits=0;for(unsigned i=sizeof(prefix)-1;i<(unsigned)n;i++){int v=b64value(text[i]);if(v<0)break;acc=(acc<<6)|(unsigned)v;bits+=6;if(bits>=8){bits-=8;if(j>=sizeof(authorized))return 0;authorized[j++]=(uint8_t)(acc>>bits);}}
    uint8_t expected[19];unsigned l=addname(expected,hostalg);put32(expected+l,32);return j==51&&!bits&&same(authorized,expected,19);
}
static int load_host(void){uint8_t seed[32],pk[32];static const uint8_t zero[32]={0};int ok=0;if(readfile(HOSTFILE,seed,32)!=32){struct vm_stat st;if(!vibe_lstat(HOSTFILE,&st)||vibe_errno!=2||ssh_random(seed,32)||vibe_create(HOSTFILE,seed,32))goto end;}if(!crypto_verify32(seed,zero))goto end;crypto_ed25519_key_pair(hostsk,pk,seed);unsigned n=addname(hostblob,hostalg);addstr(hostblob+n,pk,32);ok=1;end:crypto_wipe(seed,32);return ok;}
/* Connection protocol: one channel per SSH connection. */
static int ch_simple(unsigned type){out[5]=type;put32(out+6,peer);return send_packet(5);}
static int ch_adjust(unsigned n){out[5]=93;put32(out+6,peer);put32(out+10,n);return send_packet(9);}
static int ch_data(const void *data,unsigned n){const uint8_t *p=data;while(n){unsigned z=n>4096?4096:n;if(z>peermax)z=peermax;if(z>peerwin)z=peerwin;if(!z)return 0;out[5]=94;put32(out+6,peer);addstr(out+10,p,z);if(!send_packet(9+z))return 0;peerwin-=z;p+=z;n-=z;}return 1;}
static int ch_text(const char *s){return ch_data(s,slen(s));}
static int finish(unsigned status){out[5]=98;put32(out+6,peer);unsigned n=5+addname(out+10,"exit-status");out[5+n++]=0;put32(out+5+n,status);n+=4;return send_packet(n)&&ch_simple(96)&&ch_simple(97);}
/* Keep original SSH transport and authenticated session, replace executable
 * launch with a deliberately restricted read-only native diagnostic shell. */
static char line[1024],capture[1024];static unsigned used;
static int shell_prompt(void){return ch_text("vibemach$ ");}
static unsigned command(char *cmd){if(!strcmp(cmd,"exit"))return 256;unsigned rc=0;if(!strcmp(cmd,"help"))vibe_snprintf(capture,sizeof(capture),"help status ip uptime ssh-fingerprint exit\nSFTP: dedicated /disk/ssh-share only.\n");else if(!strcmp(cmd,"status"))vibe_snprintf(capture,sizeof(capture),"VibeMach 0.3.4 SSH diagnostic shell; SFTP %s\n",allow_upload?"read/create":"read-only");else if(!strcmp(cmd,"ssh-fingerprint"))vibe_snprintf(capture,sizeof(capture),"%s\n",host_fingerprint);else if(!strcmp(cmd,"uptime"))vibe_snprintf(capture,sizeof(capture),"%u seconds\n",(unsigned)(now_ms()/1000));else if(!strcmp(cmd,"ip")){struct vm_net_info n;if(vibe_net_info(&n))return 257;vibe_snprintf(capture,sizeof(capture),"IPv4: %u.%u.%u.%u\n",n.address>>24,(n.address>>16)&255,(n.address>>8)&255,n.address&255);}else{vibe_snprintf(capture,sizeof(capture),"Command not available in diagnostic shell\n");rc=127;}if(pty){char buf[2048];unsigned n=0;for(unsigned i=0;capture[i]&&n+2<sizeof(buf);i++){if(capture[i]=='\n')buf[n++]='\r';buf[n++]=capture[i];}if(!ch_data(buf,n))return 257;}else if(!ch_text(capture))return 257;return rc;}
#include "sftp-mini.h"
static int shell_feed(const uint8_t *p,unsigned n){for(unsigned i=0;i<n;i++){unsigned c=p[i];if(c==3){used=0;if(!ch_text("^C\r\n")||!shell_prompt())return 0;}else if(c==4&&!used){finish(0);return 0;}else if(c=='\r'||c=='\n'){if(c=='\n'&&i&&p[i-1]=='\r')continue;line[used]=0;if(pty&&!ch_text("\r\n"))return 0;unsigned rc=command(line);used=0;if(rc==256){finish(0);return 0;}if(rc==257||!shell_prompt())return 0;}else if(c==8||c==127){if(used){used--;if(pty&&!ch_text("\b \b"))return 0;}}else if(c>=32&&c<=126&&used<sizeof(line)-1){line[used++]=(char)c;if(pty){char b=(char)c;if(!ch_data(&b,1))return 0;}}}return 1;}
static int session(void){
    channel=mode=pty=0;used=0;sftp_reset();int type;while((type=packet())>=0){reader r={incoming+6,inlen-1,0};
        if(type==1)return 1;if(type==2||type==4)continue;if(type==20){server_log("SSH: rekey requested; reconnect.\n");return 0;}
        if(type==80){unsigned n;rs(&r,&n);unsigned want=r8(&r);if(r.bad)return 0;if(want&&!simple(82))return 0;continue;}
        if(type==90){unsigned n;const uint8_t *kind=rs(&r,&n);uint32_t id=r32(&r),w=r32(&r),m=r32(&r);if(r.bad)return 0;if(channel||!eq(kind,n,"session")||!done(&r)||!m){out[5]=92;put32(out+6,id);put32(out+10,1);unsigned len=9+addname(out+14,"Only one session supported");len+=addname(out+5+len,"");if(!send_packet(len))return 0;continue;}peer=id;peerwin=w;peermax=m;channel=1;out[5]=91;put32(out+6,peer);put32(out+10,0);put32(out+14,WIN);put32(out+18,WIN);if(!send_packet(17))return 0;continue;}
        if(!channel||r32(&r)!=0||r.bad)return 0;
        if(type==93){uint32_t delta=r32(&r);if(!done(&r)||delta>0xffffffffu-peerwin)return 0;peerwin+=delta;continue;}
        if(type==97){if(done(&r))ch_simple(97);return 1;}
        if(type==96){if(!done(&r))return 0;finish(0);return 1;}
        if(type==94){unsigned n;const uint8_t *p=rs(&r,&n);if(!done(&r)||n>WIN||!mode)return 0;/* command() may overwrite the SSH output buffer, never incoming. */if(!ch_adjust(n))return 0;if(mode==1){if(!shell_feed(p,n))return 1;}else if(mode==2){if(!sftp_feed(p,n))return 0;}else return 0;continue;}
        if(type!=98)return 0;unsigned n;const uint8_t *name=rs(&r,&n);unsigned want=r8(&r);if(r.bad||want>1)return 0;int accept=0,exec=0;
        if(eq(name,n,"pty-req")&&!mode){unsigned z;rs(&r,&z);for(int i=0;i<4;i++)r32(&r);rs(&r,&z);if(done(&r)){pty=1;accept=1;}}
        else if(eq(name,n,"window-change")&&pty){for(int i=0;i<4;i++)r32(&r);accept=done(&r);}
        else if(eq(name,n,"shell")&&!mode&&done(&r)){mode=1;accept=1;}
        else if(eq(name,n,"subsystem")&&!mode){if(rn(&r,"sftp")&&done(&r)){mode=2;accept=1;}}
        else if(eq(name,n,"exec")&&!mode){unsigned z;const uint8_t *p=rs(&r,&z);if(done(&r)&&z<sizeof(line)){int valid=1;for(unsigned j=0;j<z;j++)if(p[j]<32||p[j]>126)valid=0;if(valid){memcpy(line,p,z);line[z]=0;mode=3;accept=exec=1;}}}
        if(want&&!ch_simple(accept?99:100))return 0;
        if(accept&&exec){unsigned rc=command(line);if(rc!=257)finish(rc==256?0:rc);return 1;}
        if(accept&&eq(name,n,"shell")){if(!ch_text("VibeMach SSH diagnostic shell (read-only commands)\r\n")||!shell_prompt())return 0;}
    }return 0;
}
static void connection(void){seqin=seqout=0;bytesin=bytesout=0;incrypt=outcrypt=0;uint8_t linebuf[256];unsigned used=0;memcpy(linebuf,banner,slen(banner));linebuf[slen(banner)]='\r';linebuf[slen(banner)+1]='\n';if(!transfer(linebuf,slen(banner)+2,1,2000))goto end;
    while(used<254){uint8_t c;if(!transfer(&c,1,0,2000))goto end;if(c=='\n'){if(used&&linebuf[used-1]=='\r')used--;if(used>=8&&same(linebuf,"SSH-2.0-",8)&&kex((char*)linebuf,used)&&authenticate())session();break;}if((c<32&&c!='\r')||c>126)break;linebuf[used++]=c;}
end:sftp_reset();crypto_wipe(inkey,64);crypto_wipe(outkey,64);crypto_wipe(sessionid,32);crypto_wipe(incoming,sizeof(incoming));crypto_wipe(out,sizeof(out));crypto_wipe(capture,sizeof(capture));crypto_wipe(line,sizeof(line));server_log("SSH: connection closed.\n");}

/* Explicit local invocation only. Keys are never compiled into a guest image. */
int main(int argc,char **argv,char **env){(void)env;for(int i=1;i<argc;i++){if(!strcmp(argv[i],"--once"))once=1;else if(!strcmp(argv[i],"--upload"))allow_upload=1;else{vibe_printf("usage: sshd [--once] [--upload]\n");return 2;}}if(!selftest()||!load_authorized()){server_log("SSH: provision /disk/ssh-authorized with one Ed25519 public key first.\n");return 1;}if(!load_host()){server_log("SSH: host key missing or invalid; writable EXT4 and entropy required for first start.\n");return 1;}struct vm_stat st;if(vibe_lstat("/disk/ssh-share",&st)){if(vibe_errno!=2||vibe_mkdir("/disk/ssh-share")||vibe_lstat("/disk/ssh-share",&st)){server_log("SSH: share directory unavailable.\n");return 1;}}if((st.mode&0170000)!=0040000)return 1;if(vibe_restrict(VM_CAP_NETWORK|VM_CAP_ENTROPY|(allow_upload?VM_CAP_DISK_WRITE:0)))return 1;listener=vibe_tcp_listen(22);if(listener<0){vibe_printf("SSH: listen error %d\n",vibe_errno);return 1;}fingerprint();server_log("[SSH] Listening port 22, public-key only.\n");for(;;){sock=vibe_tcp_accept(listener);if(sock<0){if(vibe_errno!=11)break;vibe_nanosleep(20000000);continue;}connection();for(unsigned i=0;i<200;i++){int r=vibe_tcp_drain(sock);if(r!=0)break;vibe_nanosleep(10000000);}vibe_tcp_close(sock);sock=-1;if(once)break;}vibe_tcp_close(listener);crypto_wipe(hostsk,sizeof(hostsk));return 0;}
