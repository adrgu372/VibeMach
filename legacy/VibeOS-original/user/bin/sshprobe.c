/* VibeOS SSH KEX diagnostic. Host key lives in RAM only; no encrypted session
 * or user authentication. Do not expose this service outside the test LAN. */
#include "../lib/vibe.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "../ssh/sha256.h"
static const char banner[]="SSH-2.0-VibeOS_probe_0.3";
static const char hostalg[]="ssh-ed25519";
static uint8_t incoming[35000], out[512], hostblob[51], hostsk[64];
static unsigned inlen;
static int quit;
static unsigned slen(const char *s){unsigned n=0;while(s[n])n++;return n;}
static void put32(uint8_t *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static uint32_t get32(const uint8_t *p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static unsigned addstr(uint8_t *p,const void *s,unsigned n){put32(p,n);memcpy(p+4,s,n);return n+4;}
static unsigned addname(uint8_t *p,const char *s){return addstr(p,s,slen(s));}
static int stopped(kapi_t *k){if(vibe_has_key(k)){int c=vibe_getc(k);if(c=='q'||c=='Q'||c==3)quit=1;}return quit||!k->net_get_ip();}
static int transfer(kapi_t *k,int s,uint8_t *p,unsigned n,int send){
    unsigned long start=k->get_uptime_ticks();
    while(n&&k->get_uptime_ticks()-start<2000){if(stopped(k))return 0;int x=send?k->tcp_send(s,p,n):k->tcp_recv(s,p,n);if(x<0||(unsigned)x>n)return 0;if(x){p+=x;n-=(unsigned)x;}else k->yield();}return !n;
}
static int packet(kapi_t *k,int s){
    if(!transfer(k,s,incoming,4,0))return -1;unsigned n=get32(incoming);
    if(n<12||n>sizeof(incoming)-4||(n+4)%8)return -1;
    if(!transfer(k,s,incoming+4,n,0))return -1;unsigned pad=incoming[4];
    if(pad<4||pad+2>n)return -1;inlen=n-pad-1;return incoming[5];
}
static int send_packet(kapi_t *k,int s,unsigned n){
    unsigned pad=8-(n+5)%8;if(pad<4)pad+=8;
    if(n+5+pad>sizeof(out)||k->random_bytes(out+5+n,pad))return 0;
    put32(out,n+pad+1);out[4]=pad;return transfer(k,s,out,n+5+pad,1);
}
static void hashstr(ssh_sha256 *h,const void *p,unsigned n){uint8_t b[4];put32(b,n);sh_update(h,b,4);sh_update(h,p,n);}
static void hashmp(ssh_sha256 *h,const uint8_t k[32]){
    unsigned i=0;while(i<32&&!k[i])i++;
    uint8_t b[37];unsigned n=32-i, extra=n&&(k[i]&128);put32(b,n+extra);if(extra)b[4]=0;memcpy(b+4+extra,k+i,n);sh_update(h,b,4+extra+n);crypto_wipe(b,sizeof(b));
}
static void fingerprint(kapi_t *k){
    static const char b64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    uint8_t hash[32];char text[44];ssh_sha256 h;sh_init(&h);sh_update(&h,hostblob,sizeof(hostblob));sh_final(&h,hash);
    unsigned acc=0,bits=0,j=0;for(unsigned i=0;i<32;i++){acc=(acc<<8)|hash[i];bits+=8;while(bits>=6){bits-=6;text[j++]=b64[(acc>>bits)&63];}}if(bits)text[j++]=b64[(acc<<(6-bits))&63];text[j]=0;
    vibe_puts(k,"Temporary host fingerprint: SHA256:");vibe_puts(k,text);vibe_puts(k,"\n");
}
static int selftest(void){
    static const uint8_t expected[32]={0xba,0x78,0x16,0xbf,0x8f,0x01,0xcf,0xea,0x41,0x41,0x40,0xde,0x5d,0xae,0x22,0x23,0xb0,0x03,0x61,0xa3,0x96,0x17,0x7a,0x9c,0xb4,0x10,0xff,0x61,0xf2,0x00,0x15,0xad};
    uint8_t hash[32];ssh_sha256 h;sh_init(&h);sh_update(&h,"abc",3);sh_final(&h,hash);return !crypto_verify32(hash,expected);
}
static void kexprobe(kapi_t *k,int s,const char *client,unsigned clen){
    ssh_sha256 h;uint8_t serverinit[512],qclient[32],qserver[32],ephemeral[32],shared[32],hash[32],sig[64],sigblob[83];
    unsigned n=0,serverlen=0;static const uint8_t zero[32]={0};
    const char *names[]={"curve25519-sha256","ssh-ed25519","chacha20-poly1305@openssh.com","chacha20-poly1305@openssh.com","hmac-sha2-256","hmac-sha2-256","none","none","",""};
    memset(ephemeral,0,32);memset(shared,0,32);memset(hash,0,32);memset(&h,0,sizeof(h));
    out[5+n++]=20;if(k->random_bytes(out+5+n,16))goto fail;n+=16;
    for(unsigned i=0;i<10;i++)n+=addname(out+5+n,names[i]);memset(out+5+n,0,5);n+=5;
    memcpy(serverinit,out+5,n);serverlen=n;
    if(!send_packet(k,s,n)||packet(k,s)!=20)goto fail;
    /* Preserve complete KEXINIT payloads including the message number. */
    if(inlen<22)goto fail;
    sh_init(&h);hashstr(&h,client,clen);hashstr(&h,banner,slen(banner));hashstr(&h,incoming+5,inlen);hashstr(&h,serverinit,serverlen);hashstr(&h,hostblob,sizeof(hostblob));
    if(packet(k,s)!=30||inlen!=37||get32(incoming+6)!=32)goto fail;
    memcpy(qclient,incoming+10,32);
    if(k->random_bytes(ephemeral,32))goto fail;
    crypto_x25519_public_key(qserver,ephemeral);crypto_x25519(shared,ephemeral,qclient);
    crypto_wipe(ephemeral,32);if(!crypto_verify32(shared,zero))goto fail;
    hashstr(&h,qclient,32);hashstr(&h,qserver,32);hashmp(&h,shared);sh_final(&h,hash);
    crypto_ed25519_sign(sig,hostsk,hash,32);
    if(crypto_ed25519_check(sig,hostblob+19,hash,32))goto fail;
    n=addname(sigblob,hostalg);n+=addstr(sigblob+n,sig,64);
    unsigned sn=n;n=0;out[5+n++]=31;n+=addstr(out+5+n,hostblob,sizeof(hostblob));n+=addstr(out+5+n,qserver,32);n+=addstr(out+5+n,sigblob,sn);
    if(!send_packet(k,s,n))goto fail;
    vibe_puts(k,"KEX_ECDH_REPLY sent; awaiting client NEWKEYS.\n");
    /* Client NEWKEYS itself is still plaintext. Deliberately do not send server
     * NEWKEYS: encrypted transport is not implemented yet. */
    if(packet(k,s)==21&&inlen==1)vibe_puts(k,"Client NEWKEYS received: KEX verified by client. Encrypted transport not implemented.\n");
    else vibe_puts(k,"Client NEWKEYS not received; check client log.\n");
    goto done;
fail: vibe_puts(k,"KEX failed or interrupted.\n");
done: crypto_wipe(ephemeral,sizeof(ephemeral));crypto_wipe(shared,sizeof(shared));crypto_wipe(hash,sizeof(hash));crypto_wipe(&h,sizeof(h));
}
int main(kapi_t *k,int argc,char **argv){
    (void)argc;(void)argv;uint8_t seed[32],pk[32];
    if(!selftest()){vibe_puts(k,"SHA-256 self-test failed.\n");return 1;}
    if(!k->net_get_ip()){vibe_puts(k,"Connect WiFi first.\n");return 1;}
    if(k->random_bytes(seed,32)){crypto_wipe(seed,32);vibe_puts(k,"Hardware RNG unavailable.\n");return 1;}
    crypto_ed25519_key_pair(hostsk,pk,seed);crypto_wipe(seed,32);
    unsigned n=addname(hostblob,hostalg);addstr(hostblob+n,pk,32);
    int listener=k->tcp_listen(22);if(listener<0){crypto_wipe(hostsk,64);vibe_puts(k,"Cannot listen on port 22.\n");return 1;}
    vibe_puts(k,"SSH KEX crypto probe on port 22. q to stop.\n");fingerprint(k);quit=0;
    while(!stopped(k)){
        int s=k->tcp_accept(listener);if(s<0){k->yield();continue;}
        uint8_t line[256];unsigned used=0;memcpy(line,banner,slen(banner));line[slen(banner)]='\r';line[slen(banner)+1]='\n';
        if(transfer(k,s,line,slen(banner)+2,1)){
            unsigned long start=k->get_uptime_ticks();
            while(k->get_uptime_ticks()-start<2000&&!stopped(k)){
                uint8_t c;int r=k->tcp_recv(s,&c,1);if(r<0)break;if(!r){k->yield();continue;}
                if(c=='\n'){if(used&&line[used-1]=='\r')used--;if(used>=8&&line[0]=='S'&&line[1]=='S'&&line[2]=='H'&&line[3]=='-'&&line[4]=='2'&&line[5]=='.'&&line[6]=='0'&&line[7]=='-')kexprobe(k,s,(char*)line,used);break;}
                if(used>=254||(c<32&&c!='\r')||c>126)break;line[used++]=c;
            }
        }k->tcp_close(s);
    }k->tcp_close(listener);crypto_wipe(hostsk,64);return 0;
}
