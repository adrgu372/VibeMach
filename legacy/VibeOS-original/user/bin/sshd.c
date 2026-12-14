/* VibeOS SSH development server. Experimental, single trusted administrator.
 * Protocol: RFC4252/4253/4254/8731, OpenSSH chacha20-poly1305.
 * No sandbox: native VibeOS programs execute at EL1. LAN testing only. */
#include "../lib/vibe.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "../ssh/sha256.h"
#define STAGE "/sshfiles"
#define HOSTFILE "/ssh_host_seed.bin"
#define AUTHFILE "/ssh_authorized_keys"
#define WIN 8192u
#define MAX_FILE (4u*1024u*1024u)
static const char banner[]="SSH-2.0-VibeOS_sshd_0.2";
static const char hostalg[]="ssh-ed25519";
static kapi_t *K;
static uint8_t incoming[35000], out[35000], hostblob[51], hostsk[64], authorized[51];
static uint8_t inkey[64], outkey[64], sessionid[32];
static uint32_t seqin, seqout, inlen, peer, peerwin, peermax;
static unsigned long bytesin, bytesout;
static int incrypt,outcrypt,quit, sock, mode, channel, pty;
static int automatic, link_lost;
static unsigned long last_link_check;
static uint32_t bound_ip;
/* Background daemon must not consume global keyboard or desktop stdio. */
static void server_log(const char *s){if(automatic&&K->uart_puts)K->uart_puts(s);else vibe_puts(K,s);}
static unsigned slen(const char *s){return (unsigned)strlen(s);}
static void put32(uint8_t *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static uint32_t get32(const uint8_t *p){return ((uint32_t)p[0]<<24)|((uint32_t)p[1]<<16)|((uint32_t)p[2]<<8)|p[3];}
static void put64(uint8_t *p,uint64_t v){put32(p,(uint32_t)(v>>32));put32(p+4,(uint32_t)v);}
static unsigned addstr(uint8_t *p,const void *s,unsigned n){put32(p,n);memcpy(p+4,s,n);return n+4;}
static unsigned addname(uint8_t *p,const char *s){return addstr(p,s,slen(s));}
static int same(const void *a,const void *b,unsigned n){const uint8_t *x=a,*y=b;unsigned d=0;while(n--)d|=*x++^*y++;return !d;}
static int stopped(void){
    if(!automatic&&vibe_has_key(K)){int c=vibe_getc(K);if(c=='q'||c=='Q'||c==3)quit=1;}
    if(!K->net_get_ip()||(automatic&&K->net_get_ip()!=bound_ip))link_lost=1;
    if(automatic&&!link_lost&&K->get_uptime_ticks()-last_link_check>=500){
        wifi_status_t st;last_link_check=K->get_uptime_ticks();
        if(K->wifi_status(&st)<0||st.state!=3||st.ip!=bound_ip)link_lost=1;
    }
    return quit||link_lost;
}
static int transfer(uint8_t *p,unsigned n,int send,unsigned timeout){
    unsigned long start=K->get_uptime_ticks();
    while(n&&K->get_uptime_ticks()-start<timeout){if(stopped())return 0;unsigned chunk=n>1024?1024:n;int x=send?K->tcp_send(sock,p,chunk):K->tcp_recv(sock,p,chunk);if(x<0||(unsigned)x>chunk)return 0;if(x){p+=x;n-=(unsigned)x;start=K->get_uptime_ticks();}else K->yield();}return !n;
}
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
    if(seqout>=1000000||bytesout>=512UL*1024*1024||size+16>sizeof(out)||K->random_bytes(out+5+n,pad))return 0;
    put32(out,n+pad+1);out[4]=pad;
    if(outcrypt){uint8_t no[8],poly[32];nonce(no,seqout);crypto_chacha20_djb(poly,0,32,outkey,no,0);crypto_chacha20_djb(out,out,4,outkey+32,no,0);crypto_chacha20_djb(out+4,out+4,size-4,outkey,no,1);crypto_poly1305(out+size,out,size,poly);crypto_wipe(poly,32);size+=16;}
    if(!transfer(out,size,1,2000))return 0;seqout++;bytesout+=size;return 1;
}
static int simple(unsigned msg){out[5]=msg;return send_packet(1);}
static void hashstr(ssh_sha256 *h,const void *p,unsigned n){uint8_t b[4];put32(b,n);sh_update(h,b,4);sh_update(h,p,n);}
static void hashmp(ssh_sha256 *h,const uint8_t k[32]){unsigned i=0;while(i<32&&!k[i])i++;uint8_t b[37];unsigned n=32-i,extra=n&&(k[i]&128);put32(b,n+extra);if(extra)b[4]=0;memcpy(b+4+extra,k+i,n);sh_update(h,b,4+extra+n);crypto_wipe(b,sizeof(b));}
static void derive(uint8_t key[64],const uint8_t shared[32],const uint8_t hash[32],uint8_t letter){ssh_sha256 h;sh_init(&h);hashmp(&h,shared);sh_update(&h,hash,32);sh_update(&h,&letter,1);sh_update(&h,hash,32);sh_final(&h,key);sh_init(&h);hashmp(&h,shared);sh_update(&h,hash,32);sh_update(&h,key,32);sh_final(&h,key+32);}
static void fingerprint(void){static const char b64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";uint8_t hash[32];char text[44];ssh_sha256 h;sh_init(&h);sh_update(&h,hostblob,sizeof(hostblob));sh_final(&h,hash);unsigned acc=0,bits=0,j=0;for(unsigned i=0;i<32;i++){acc=(acc<<8)|hash[i];bits+=8;while(bits>=6){bits-=6;text[j++]=b64[(acc>>bits)&63];}}if(bits)text[j++]=b64[(acc<<(6-bits))&63];text[j]=0;server_log("Host fingerprint: SHA256:");server_log(text);server_log("\n");}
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
    out[5+n++]=20;if(K->random_bytes(out+5+n,16))goto end;n+=16;
    for(unsigned i=0;i<10;i++)n+=addname(out+5+n,names[i]);memset(out+5+n,0,5);n+=5;memcpy(serverinit,out+5,n);serverlen=n;
    if(!send_packet(n)||packet()!=20||inlen<22)goto end;
    /* This prototype only supports first_kex_packet_follows=false. */
    reader r={incoming+22,inlen-17,0};for(unsigned i=0;i<10;i++){unsigned l;rs(&r,&l);}unsigned follows=r8(&r);uint32_t reserved=r32(&r);if(!done(&r)||follows||reserved)goto end;
    sh_init(&h);hashstr(&h,client,clen);hashstr(&h,banner,slen(banner));hashstr(&h,incoming+5,inlen);hashstr(&h,serverinit,serverlen);hashstr(&h,hostblob,sizeof(hostblob));
    if(packet()!=30||inlen!=37||get32(incoming+6)!=32)goto end;memcpy(qclient,incoming+10,32);
    if(K->random_bytes(ephemeral,32))goto end;crypto_x25519_public_key(qserver,ephemeral);crypto_x25519(shared,ephemeral,qclient);crypto_wipe(ephemeral,32);if(!crypto_verify32(shared,zero))goto end;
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
static int readfile(const char *path,uint8_t *buf,unsigned cap){void *f=K->open(path);if(!f)return -1;int n=K->file_size(f);if(K->is_dir(f)||n<0||(unsigned)n>cap){K->close(f);return -1;}int x=K->read(f,(char*)buf,n,0);K->close(f);return x==n?n:-1;}
static int writefile(const char *path,const uint8_t *buf,unsigned n){void *f=K->open(path);if(!f){if(!K->create(path))return 0;f=K->open(path);}if(!f)return 0;int x=K->is_dir(f)?-1:K->write(f,(const char*)buf,n);K->close(f);return x==(int)n;}
static int b64value(unsigned c){if(c>='A'&&c<='Z')return c-'A';if(c>='a'&&c<='z')return c-'a'+26;if(c>='0'&&c<='9')return c-'0'+52;if(c=='+')return 62;if(c=='/')return 63;return -1;}
static int load_authorized(void){uint8_t text[512];int n=readfile(AUTHFILE,text,sizeof(text));static const char prefix[]="ssh-ed25519 ";if(n<80||!same(text,prefix,sizeof(prefix)-1))return 0;unsigned j=0,acc=0,bits=0;for(unsigned i=sizeof(prefix)-1;i<(unsigned)n;i++){int v=b64value(text[i]);if(v<0)break;acc=(acc<<6)|(unsigned)v;bits+=6;if(bits>=8){bits-=8;if(j>=sizeof(authorized))return 0;authorized[j++]=(uint8_t)(acc>>bits);}}
    uint8_t expected[19];unsigned l=addname(expected,hostalg);put32(expected+l,32);return j==51&&!bits&&same(authorized,expected,19);
}
static int load_host(void){uint8_t seed[32],check[32],pk[32];static const uint8_t zero[32]={0};void *f=K->open(HOSTFILE);int ok=0;if(f){K->close(f);if(readfile(HOSTFILE,seed,32)!=32)goto end;}else{if(K->random_bytes(seed,32)||!crypto_verify32(seed,zero)||!writefile(HOSTFILE,seed,32)||readfile(HOSTFILE,check,32)!=32||crypto_verify32(seed,check))goto end;}if(!crypto_verify32(seed,zero))goto end;crypto_ed25519_key_pair(hostsk,pk,seed);unsigned n=addname(hostblob,hostalg);addstr(hostblob+n,pk,32);ok=1;
end:crypto_wipe(seed,32);crypto_wipe(check,32);return ok;}
/* Connection protocol: one channel per SSH connection. */
static int ch_simple(unsigned type){out[5]=type;put32(out+6,peer);return send_packet(5);}
static int ch_adjust(unsigned n){out[5]=93;put32(out+6,peer);put32(out+10,n);return send_packet(9);}
static int ch_data(const void *data,unsigned n){const uint8_t *p=data;while(n){unsigned z=n>4096?4096:n;if(z>peermax)z=peermax;if(z>peerwin)z=peerwin;if(!z)return 0;out[5]=94;put32(out+6,peer);addstr(out+10,p,z);if(!send_packet(9+z))return 0;peerwin-=z;p+=z;n-=z;}return 1;}
static int ch_text(const char *s){return ch_data(s,slen(s));}
static int finish(unsigned status){out[5]=98;put32(out+6,peer);unsigned n=5+addname(out+10,"exit-status");out[5+n++]=0;put32(out+5+n,status);n+=4;return send_packet(n)&&ch_simple(96)&&ch_simple(97);}
/* SFTP v3, flat staging directory. Files are committed only on CLOSE.
 * No chmod, symlink, rename, delete, directories or boot-file access. */
static uint8_t sf_in[65540],sf_out[8192];static unsigned sf_used;static int sf_ready;
typedef struct {int kind;void *node;char path[256];uint8_t *data;unsigned size,cap,index;uint32_t token;} handle;
static handle handles[4];static uint32_t token_counter;
static void free_handle(handle *h){if(h->node)K->close(h->node);if(h->data){crypto_wipe(h->data,h->cap);K->free(h->data);}memset(h,0,sizeof(*h));}
static void cleanup_handles(void){for(unsigned i=0;i<4;i++)free_handle(&handles[i]);sf_used=0;sf_ready=0;}
static handle *new_handle(void){for(unsigned i=0;i<4;i++)if(!handles[i].kind){handles[i].token=++token_counter;if(!token_counter)handles[i].token=++token_counter;return &handles[i];}return 0;}
static handle *get_handle(reader *r){unsigned n;const uint8_t *p=rs(r,&n);if(r->bad||n!=4)return 0;uint32_t token=get32(p);for(unsigned i=0;i<4;i++)if(handles[i].kind&&handles[i].token==token)return &handles[i];return 0;}
static int flatpath(reader *r,char path[256]){unsigned n;const uint8_t *p=rs(r,&n);if(r->bad)return 0;if(n==0||eq(p,n,".")||eq(p,n,"/")||eq(p,n,STAGE)||eq(p,n,STAGE "/")){strcpy(path,STAGE);return 1;}if(n>10&&same(p,STAGE "/",10)){p+=10;n-=10;}else if(n>1&&p[0]=='/'){p++;n--;}else if(n>2&&p[0]=='.'&&p[1]=='/'){p+=2;n-=2;}if(!n||n>120||p[0]=='.'||p[n-1]=='.'||p[n-1]==' ')return 0;for(unsigned i=0;i<n;i++){unsigned c=p[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_'||c=='-'||c=='.'||c==' '))return 0;}strcpy(path,STAGE "/");memcpy(path+10,p,n);path[10+n]=0;return 1;}
static int sf_send(unsigned n){put32(sf_out,n);return ch_data(sf_out,n+4);}
static int sf_status(uint32_t id,unsigned code,const char *msg){sf_out[4]=101;put32(sf_out+5,id);put32(sf_out+9,code);unsigned n=9+addname(sf_out+13,msg);n+=addname(sf_out+4+n,"");return sf_send(n);}
static int sf_handle(uint32_t id,handle *h){sf_out[4]=102;put32(sf_out+5,id);put32(sf_out+9,4);put32(sf_out+13,h->token);return sf_send(13);}
static unsigned attrs(uint8_t *p,int dir,unsigned size){put32(p,5);put64(p+4,size);put32(p+12,dir?0040755:0100644);return 16;}
static int sf_attrs(uint32_t id,int dir,unsigned size){sf_out[4]=105;put32(sf_out+5,id);return sf_send(5+attrs(sf_out+9,dir,size));}
static int sf_name(uint32_t id,const char *name,int dir,unsigned size){sf_out[4]=104;put32(sf_out+5,id);put32(sf_out+9,1);unsigned n=9+addname(sf_out+13,name);n+=addname(sf_out+4+n,name);n+=attrs(sf_out+4+n,dir,size);return sf_send(n);}
static int sf_skip_attrs(reader *r){uint32_t f=r32(r);if(f&~15u)return 0;if(f&1)r64(r);if(f&2){r32(r);r32(r);}if(f&4)r32(r);if(f&8){r32(r);r32(r);}return done(r);}
static int reserve(handle *h,unsigned end){
    if(end>MAX_FILE)return 0;
    if(end<=h->cap)return 1;
    unsigned cap=h->cap?h->cap:4096;
    while(cap<end)cap*=2;
    uint8_t *b=K->malloc(cap);if(!b)return 0;
    if(h->data){memcpy(b,h->data,h->size);crypto_wipe(h->data,h->cap);K->free(h->data);}
    h->data=b;h->cap=cap;return 1;
}
static int sf_request(const uint8_t *p,unsigned n){
    reader r={p,n,0};unsigned type=r8(&r);uint32_t id=r32(&r);if(r.bad)return 0;
    if(!sf_ready){if(type!=1||id<3||!done(&r))return 0;sf_ready=1;sf_out[4]=2;put32(sf_out+5,3);return sf_send(5);}
    char path[256];handle *h;void *f;unsigned z;uint64_t off;
    if(type==16||type==17||type==7||type==11||type==3){if(!flatpath(&r,path))return sf_status(id,3,"Path outside staging directory or invalid filename");}
    switch(type){
    case 16:if(!done(&r))break;return sf_name(id,path,strcmp(path,STAGE)==0,0);
    case 17:case 7:if(!done(&r))break;f=K->open(path);if(!f)return sf_status(id,2,"No such file");{int dir=K->is_dir(f),sz=K->file_size(f);K->close(f);return sf_attrs(id,dir,sz<0?0:(unsigned)sz);}
    case 11:if(!done(&r)||strcmp(path,STAGE))break;h=new_handle();if(!h)return sf_status(id,4,"Too many handles");f=K->open(path);if(!f||!K->is_dir(f)){if(f)K->close(f);return sf_status(id,2,"No directory");}h->kind=3;h->node=f;return sf_handle(id,h);
    case 12:h=get_handle(&r);if(!h||h->kind!=3||!done(&r))break;for(unsigned j=0;j<256;j++){char name[128];uint8_t t; if(K->readdir(h->node,h->index++,name,sizeof(name),&t))return sf_status(id,1,"EOF");name[127]=0;if(!strcmp(name,".")||!strcmp(name,".."))continue;char full[256];strcpy(full,STAGE "/");strcat(full,name);f=K->open(full);if(!f)continue;int dir=K->is_dir(f),sz=K->file_size(f);K->close(f);return sf_name(id,name,dir,sz<0?0:(unsigned)sz);}return sf_status(id,4,"Directory scan limit");
    case 3:{
        uint32_t flags=r32(&r);
        if(!sf_skip_attrs(&r)||!strcmp(path,STAGE))break;
        h=new_handle();if(!h)return sf_status(id,4,"Too many handles");
        if(flags==1){
            f=K->open(path);if(!f)return sf_status(id,2,"No such file");
            int sz=K->file_size(f);if(K->is_dir(f)||sz<0){K->close(f);break;}
            h->node=f;h->size=(unsigned)sz;h->kind=1;
        }else if((flags&~(2u|8u|16u|32u))==0&&(flags&2)&&(!(flags&32)||(flags&8))){
            f=K->open(path);
            if(f){
                int dir=K->is_dir(f),sz=K->file_size(f);
                if(dir||(flags&32)){K->close(f);return sf_status(id,4,"File exists");}
                /* SCP may request WRITE|CREAT without TRUNC. Preserve old tail
                   until FSETSTAT gives the final length. Never silently truncate. */
                if(!(flags&16)){
                    if(sz<0||(unsigned)sz>MAX_FILE){K->close(f);return sf_status(id,4,"Existing file too large");}
                    if(sz&&(!reserve(h,(unsigned)sz)||K->read(f,(char*)h->data,(size_t)sz,0)!=sz)){
                        K->close(f);free_handle(h);return sf_status(id,4,"Cannot read existing file");
                    }
                    h->size=(unsigned)sz;
                }
                K->close(f);
            }else if(!(flags&8))return sf_status(id,2,"No such file");
            h->kind=2;strcpy(h->path,path);
        }else return sf_status(id,8,"Unsupported open flags");
        return sf_handle(id,h);
    }
    case 4:h=get_handle(&r);if(!h||!done(&r))break;{int ok=h->kind!=4&&(h->kind!=2||writefile(h->path,h->data?h->data:(const uint8_t*)"",h->size));free_handle(h);return sf_status(id,ok?0:4,ok?"OK":"Commit failed");}
    case 5:h=get_handle(&r);off=r64(&r);z=r32(&r);if(!h||h->kind!=1||!done(&r))break;if(off>=h->size)return sf_status(id,1,"EOF");if(z>4096)z=4096;if(z>h->size-off)z=(unsigned)(h->size-off);if(!z)return sf_status(id,1,"EOF");{int x=K->read(h->node,(char*)sf_out+13,z,(size_t)off);if(x<=0||(unsigned)x>z)return sf_status(id,x==0?1:4,"Read ended");sf_out[4]=103;put32(sf_out+5,id);put32(sf_out+9,(unsigned)x);return sf_send(9+(unsigned)x);}
    case 6:{
        h=get_handle(&r);off=r64(&r);const uint8_t *data=rs(&r,&z);
        if(!h||h->kind!=2||!done(&r))break;
        if(off>h->size||off>MAX_FILE||z>MAX_FILE-off||!reserve(h,(unsigned)off+z)){
            h->kind=4;return sf_status(id,4,"Sequential upload only, max 4 MiB");
        }
        unsigned end=(unsigned)off+z;if(z)memcpy(h->data+off,data,z);
        if(end>h->size)h->size=end;return sf_status(id,0,"OK");
    }
    case 8:h=get_handle(&r);if(!h||!done(&r))break;return sf_attrs(id,h->kind==3,h->size);
    case 10:{ /* FSETSTAT: size only; no fictitious POSIX metadata on FAT32 */
        h=get_handle(&r);uint32_t flags=r32(&r);uint64_t size=0;
        if(flags&1)size=r64(&r);
        if(!h||h->kind!=2||r.bad)break;
        if(flags&~1u)return sf_status(id,8,"POSIX metadata unsupported");
        if(!done(&r))break;
        if(flags&1){
            if(size>MAX_FILE||!reserve(h,(unsigned)size)){h->kind=4;return sf_status(id,4,"Size exceeds limit");}
            if(size>h->size)memset(h->data+h->size,0,(size_t)size-h->size);
            h->size=(unsigned)size;
        }
        return sf_status(id,0,"OK");
    }
    default:return sf_status(id,8,"Unsupported operation");
    }return sf_status(id,5,"Invalid request");
}
static int sf_feed(const uint8_t *p,unsigned n){if(n>sizeof(sf_in)-sf_used)return 0;memcpy(sf_in+sf_used,p,n);sf_used+=n;while(sf_used>=4){unsigned len=get32(sf_in);if(len<5||len>sizeof(sf_in)-4)return 0;if(sf_used<len+4)break;if(!sf_request(sf_in+4,len))return 0;unsigned left=sf_used-len-4;for(unsigned j=0;j<left;j++)sf_in[j]=sf_in[len+4+j];sf_used=left;}return 1;}
/* Minimal line-oriented shell. Child stdio is captured via opt-in KAPI. */
static char line[1024],capture[32768];static unsigned used,capused;static int truncated;
static void capc(char c){if(capused<sizeof(capture))capture[capused++]=c;else truncated=1;}
static void caps(const char *s){while(*s)capc(*s++);}
static int send_capture(void){
    if(!pty)return ch_data(capture,capused);
    char buf[1024];unsigned n=0;char prev=0;
    for(unsigned i=0;i<capused;i++){
        char c=capture[i];
        if(c=='\n'&&prev!='\r')buf[n++]='\r';
        buf[n++]=c;prev=c;
        if(n>=sizeof(buf)-1){if(!ch_data(buf,n))return 0;n=0;}
    }
    return !n||ch_data(buf,n);
}
static int shell_prompt(void){return ch_text("vibe:/sshfiles$ ");}
static unsigned command(char *cmd){char *argv[33];unsigned argc=0;char *r=cmd,*w=cmd;while(*r){while(*r==' '||*r=='\t')r++;if(!*r)break;if(argc>=32){ch_text("Too many arguments\r\n");return 2;}argv[argc++]=w;int q=0;while(*r){char c=*r++;if(!q&&(c==' '||c=='\t'))break;if(c=='\''||c=='\"'){if(!q){q=c;continue;}if(q==c){q=0;continue;}}if(c=='\\'&&*r&&q!='\'')c=*r++;*w++=c;}if(q){ch_text("Unclosed quote\r\n");return 2;}*w++=0;}argv[argc]=0;if(!argc)return 0;
    if(!strcmp(argv[0],"help")){ch_text("Commands: help, pwd, ls, cat, tcc, /sshfiles/PROGRAM, exit. Use absolute file paths. No pipes, redirects or interactive child programs.\r\n");return 0;}
    if(!strcmp(argv[0],"pwd")){ch_text(STAGE "\r\n");return 0;}
    if(!strcmp(argv[0],"exit"))return 256;
    char path[256];const char *name=argv[0];if(!strncmp(name,"./",2)){if(slen(name)>120)return 2;strcpy(path,STAGE "/");strcat(path,name+2);}else if(name[0]=='/'){if(slen(name)>200)return 2;strcpy(path,name);}else{if(slen(name)>120)return 2;strcpy(path,"/bin/");strcat(path,name);}
    /* Restrict explicit executable locations to /bin or /sshfiles; no nesting. */
    const char *base=0;if(!strncmp(path,"/bin/",5))base=path+5;else if(!strncmp(path,STAGE "/",10))base=path+10;if(!base||!*base||base[0]=='.'){ch_text("Invalid executable path\r\n");return 126;}for(const char *p=base;*p;p++)if(*p=='/'||*p=='\\'){ch_text("Invalid executable path\r\n");return 126;}
    if(!strcmp(path,"/bin/ls")&&argc==1){argv[argc++]=(char*)STAGE;argv[argc]=0;}
    /* No global cwd change; pass absolute paths to native programs. */
    capused=0;truncated=0;int rc=K->exec_remote(path,(int)argc,argv,capc,caps);if(capused&&!send_capture())return 257;if(truncated&&!ch_text("\r\n[output truncated]\r\n"))return 257;if(rc<0){ch_text("Cannot run program\r\n");return 127;}return (unsigned)rc&255;
}
static int shell_feed(const uint8_t *p,unsigned n){for(unsigned i=0;i<n;i++){unsigned c=p[i];if(c==3){used=0;if(!ch_text("^C\r\n")||!shell_prompt())return 0;}else if(c==4&&!used){finish(0);return 0;}else if(c=='\r'||c=='\n'){if(c=='\n'&&i&&p[i-1]=='\r')continue;line[used]=0;if(pty&&!ch_text("\r\n"))return 0;unsigned rc=command(line);used=0;if(rc==256){finish(0);return 0;}if(rc==257||!shell_prompt())return 0;}else if(c==8||c==127){if(used){used--;if(pty&&!ch_text("\b \b"))return 0;}}else if(c>=32&&c<=126&&used<sizeof(line)-1){line[used++]=(char)c;if(pty){char b=(char)c;if(!ch_data(&b,1))return 0;}}}return 1;}
static int session(void){
    channel=mode=pty=0;used=0;cleanup_handles();int type;while((type=packet())>=0){reader r={incoming+6,inlen-1,0};
        if(type==1)return 1;if(type==2||type==4)continue;if(type==20){server_log("SSH: rekey requested; reconnect.\n");return 0;}
        if(type==80){unsigned n;rs(&r,&n);unsigned want=r8(&r);if(r.bad)return 0;if(want&&!simple(82))return 0;continue;}
        if(type==90){unsigned n;const uint8_t *kind=rs(&r,&n);uint32_t id=r32(&r),w=r32(&r),m=r32(&r);if(r.bad)return 0;if(channel||!eq(kind,n,"session")||!done(&r)||!m){out[5]=92;put32(out+6,id);put32(out+10,1);unsigned len=9+addname(out+14,"Only one session supported");len+=addname(out+5+len,"");if(!send_packet(len))return 0;continue;}peer=id;peerwin=w;peermax=m;channel=1;out[5]=91;put32(out+6,peer);put32(out+10,0);put32(out+14,WIN);put32(out+18,WIN);if(!send_packet(17))return 0;continue;}
        if(!channel||r32(&r)!=0||r.bad)return 0;
        if(type==93){uint32_t delta=r32(&r);if(!done(&r)||delta>0xffffffffu-peerwin)return 0;peerwin+=delta;continue;}
        if(type==97){if(done(&r))ch_simple(97);return 1;}
        if(type==96){if(!done(&r))return 0;unsigned rc=0;if(mode==2){for(unsigned i=0;i<4;i++)if(handles[i].kind==2||handles[i].kind==4)rc=1;}finish(rc);return 1;}
        if(type==94){unsigned n;const uint8_t *p=rs(&r,&n);if(!done(&r)||n>WIN||!mode)return 0;/* command() may overwrite the SSH output buffer, never incoming. */if(!ch_adjust(n))return 0;if(mode==1){if(!shell_feed(p,n))return 1;}else if(mode==2){if(!sf_feed(p,n))return 0;}else return 0;continue;}
        if(type!=98)return 0;unsigned n;const uint8_t *name=rs(&r,&n);unsigned want=r8(&r);if(r.bad||want>1)return 0;int accept=0,exec=0;
        if(eq(name,n,"pty-req")&&!mode){unsigned z;rs(&r,&z);for(int i=0;i<4;i++)r32(&r);rs(&r,&z);if(done(&r)){pty=1;accept=1;}}
        else if(eq(name,n,"window-change")&&pty){for(int i=0;i<4;i++)r32(&r);accept=done(&r);}
        else if(eq(name,n,"shell")&&!mode&&done(&r)){mode=1;accept=1;}
        else if(eq(name,n,"subsystem")&&!mode&&rn(&r,"sftp")&&done(&r)){mode=2;accept=1;}
        else if(eq(name,n,"exec")&&!mode){unsigned z;const uint8_t *p=rs(&r,&z);if(done(&r)&&z<sizeof(line)){int valid=1;for(unsigned j=0;j<z;j++)if(p[j]<32||p[j]>126)valid=0;if(valid){memcpy(line,p,z);line[z]=0;mode=3;accept=exec=1;}}}
        if(want&&!ch_simple(accept?99:100))return 0;
        if(accept&&exec){unsigned rc=command(line);if(rc!=257)finish(rc==256?0:rc);return 1;}
        if(accept&&eq(name,n,"shell")){if(!ch_text("VibeOS SSH development shell\r\n")||!shell_prompt())return 0;}
    }return 0;
}
static void connection(void){seqin=seqout=0;bytesin=bytesout=0;incrypt=outcrypt=0;uint8_t linebuf[256];unsigned used=0;memcpy(linebuf,banner,slen(banner));linebuf[slen(banner)]='\r';linebuf[slen(banner)+1]='\n';if(!transfer(linebuf,slen(banner)+2,1,2000))goto end;
    while(used<254){uint8_t c;if(!transfer(&c,1,0,2000))goto end;if(c=='\n'){if(used&&linebuf[used-1]=='\r')used--;if(used>=8&&same(linebuf,"SSH-2.0-",8)&&kex((char*)linebuf,used)&&authenticate())session();break;}if((c<32&&c!='\r')||c>126)break;linebuf[used++]=c;}
end:cleanup_handles();crypto_wipe(inkey,64);crypto_wipe(outkey,64);crypto_wipe(sessionid,32);crypto_wipe(incoming,sizeof(incoming));crypto_wipe(out,sizeof(out));crypto_wipe(sf_in,sizeof(sf_in));crypto_wipe(sf_out,sizeof(sf_out));crypto_wipe(capture,sizeof(capture));crypto_wipe(line,sizeof(line));server_log("SSH: connection closed.\n");}
/* Read exactly one SSID/pass configuration; never print the password. */
static int wifi_config(char ssid[33],char pass[65]){
    uint8_t raw[512];int n=readfile("/etc/wifi.conf",raw,sizeof(raw)-1),ok=0;
    ssid[0]=pass[0]=0;if(n<=0)goto end;raw[n]=0;
    for(int i=0;i<n;i++)if(!raw[i])goto end;
    char *line=(char*)raw;
    while(*line){
        char *next=line;while(*next&&*next!='\n')next++;
        if(*next)*next++=0;
        unsigned len=slen(line);if(len&&line[len-1]=='\r')line[--len]=0;
        if(!strncmp(line,"ssid=",5)){
            if(len<6||len>37)goto end;strcpy(ssid,line+5);
        }else if(!strncmp(line,"pass=",5)){
            if(len>69)goto end;strcpy(pass,line+5);
        }
        line=next;
    }
    ok=ssid[0]&&(!pass[0]||slen(pass)>=8);
end:crypto_wipe(raw,sizeof(raw));return ok;
}
static void retry_pause(void){
    unsigned long start=K->get_uptime_ticks();
    while(K->get_uptime_ticks()-start<1000)K->yield();
}
static int join_wifi(void){
    char ssid[33],pass[65];int ok=0;
    if(!wifi_config(ssid,pass)){
        server_log("SSH auto: invalid /etc/wifi.conf (ssid=, pass=).\n");
        goto end;
    }
    if(!K->wifi_available()){
        server_log("SSH auto: WiFi driver unavailable.\n");goto end;
    }
    /* Always require a successful join AND DHCP. The network stack may still
       report an old/default nonzero IP after link loss or failed DHCP. */
    server_log("SSH auto: connecting WiFi.\n");
    if(K->wifi_connect(ssid,pass[0]?pass:0)==0&&K->net_get_ip()){
        wifi_status_t st;
        if(K->wifi_status(&st)==0&&st.state==3&&st.ip){bound_ip=st.ip;ok=1;}
    }
    if(!ok){K->wifi_disconnect();server_log("SSH auto: join/DHCP failed; retry in 10 s.\n");}
end:crypto_wipe(pass,sizeof(pass));crypto_wipe(ssid,sizeof(ssid));return ok;
}
int main(kapi_t *k,int argc,char **argv){
    K=k;automatic=argc>1&&!strcmp(argv[1],"--auto");
    if(k->version<3){server_log("SSH requires KAPI v3 kernel.\n");return 1;}
    if(!selftest()){server_log("SHA selftest failed.\n");return 1;}
    if(automatic&&(!k->wifi_available||!k->wifi_connect||!k->wifi_status||!k->wifi_disconnect)){
        server_log("SSH auto: missing WiFi API.\n");return 1;
    }
    if(!automatic&&!k->net_get_ip()){server_log("Network unavailable.\n");return 1;}
    if(!load_authorized()){server_log("Install one ssh-ed25519 public key in /ssh_authorized_keys.\n");return 1;}
    if(!load_host()){server_log("Host key unavailable or invalid; refusing to listen.\n");return 1;}
    void *dir=k->open(STAGE);if(!dir){k->mkdir(STAGE);dir=k->open(STAGE);}
    if(!dir||!k->is_dir(dir)){if(dir)k->close(dir);server_log("Cannot open /sshfiles.\n");crypto_wipe(hostsk,64);return 1;}
    k->close(dir);quit=0;
    server_log(automatic?"VibeOS sshd 0.2: automatic WiFi/SSH, LAN only.\n":"VibeOS sshd 0.2: LAN development only. q to stop.\n");fingerprint();
    do{
        if(automatic&&!join_wifi()){retry_pause();continue;}
        link_lost=0;last_link_check=k->get_uptime_ticks();
        int listener=k->tcp_listen(22);
        if(listener<0){server_log("Cannot listen on port 22.\n");if(automatic){retry_pause();continue;}crypto_wipe(hostsk,64);return 1;}
        server_log("SSH: listening on port 22.\n");
        while(!stopped()){
            sock=k->tcp_accept(listener);if(sock<0){k->yield();continue;}
            connection();k->tcp_close(sock);
        }
        k->tcp_close(listener);
        if(automatic&&!quit){server_log("SSH auto: link/IP changed; retry in 10 s.\n");k->wifi_disconnect();retry_pause();}
    }while(automatic&&!quit);
    crypto_wipe(hostsk,64);return 0;
}
