#ifndef VIBE_COREUTILS_H
#define VIBE_COREUTILS_H
/* Native Unix-like terminal applets for /bin/vibeutils aliases. */
#include "vibe/libc.h"

#if defined(__aarch64__) && !defined(VIBENOTE_HOST_TEST)
static long a_raw(unsigned n,uint64_t a,uint64_t b,uint64_t c){
    register uint64_t x0 asm("x0")=a,x1 asm("x1")=b,x2 asm("x2")=c,x8 asm("x8")=n;
    asm volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory");return (long)x0;
}
#else
static long a_raw(unsigned n,uint64_t a,uint64_t b,uint64_t c){(void)n;(void)a;(void)b;(void)c;return -1;}
#endif
static int a_streq(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static const char *a_base(const char *p){const char *b=p;for(const char *q=p;*q;q++)if(*q=='/')b=q+1;return b;}
static size_t a_strlen(const char *s){size_t n=0;while(s[n])n++;return n;}
static int a_join(char *out,size_t cap,const char *a,const char *b){
    size_t an=a_strlen(a),bn=a_strlen(b);int sep=an&&a[an-1]!='/';
    if(an+sep+bn+1>cap)return -1;
    for(size_t i=0;i<an;i++)out[i]=a[i];
    size_t at=an;if(sep)out[at++]='/';
    for(size_t i=0;i<=bn;i++)out[at+i]=b[i];return 0;
}
static int a_write_all(unsigned fd,const void *buf,size_t n){
    const unsigned char *p=buf;while(n){long r=vibe_write(fd,p,n);if(r<=0)return -1;p+=r;n-=(size_t)r;}return 0;
}
static int a_out(const char *s){return a_write_all(1,s,a_strlen(s));}
static int a_read_fd(int fd,unsigned char *buf,size_t n,size_t *got){
    *got=0;while(*got<n){long r=vibe_read((unsigned)fd,buf+*got,n-*got);if(r<0)return -1;if(!r)break;*got+=(size_t)r;}return 0;
}
static int a_slurp(const char *path,unsigned char **out,size_t *len,size_t limit){
    int fd=path&&(!*path||!a_streq(path,"-"))?(int)vibe_open(path,VM_O_READ):0;
    if(fd<0)return -1;
    size_t cap=4096,n=0;unsigned char *b=(unsigned char*)vibe_malloc(cap);
    if(!b){if(fd)vibe_close((unsigned)fd);vibe_errno=12;return -1;}
    for(;;){
        if(n==cap){if(cap>=limit||cap>limit/2){vibe_free(b);if(fd)vibe_close((unsigned)fd);vibe_errno=27;return -1;}cap*=2;unsigned char *nb=(unsigned char*)vibe_realloc(b,cap);if(!nb){vibe_free(b);if(fd)vibe_close((unsigned)fd);vibe_errno=12;return -1;}b=nb;}
        long r=vibe_read((unsigned)fd,b+n,cap-n);if(r<0){vibe_free(b);if(fd)vibe_close((unsigned)fd);return -1;}if(!r)break;n+=(size_t)r;
    }
    if(fd)vibe_close((unsigned)fd);*out=b;*len=n;return 0;
}
static int a_err(const char *who,const char *what){
    if(what)vibe_printf("%s: %s (error %d)\n",who,what,vibe_errno);
    else vibe_printf("%s: error %d\n",who,vibe_errno);
    return 1;
}
static int a_parse_uint(const char *s,unsigned long long *v){
    unsigned long long x=0;if(!*s)return -1;for(;*s;s++){if(*s<'0'||*s>'9')return -1;x=x*10+(unsigned)(*s-'0');}*v=x;return 0;
}
static int a_parse_ll(const char *s,long long *v){
    int neg=0;if(*s=='-'){neg=1;s++;}unsigned long long x;if(a_parse_uint(s,&x))return -1;*v=neg?-(long long)x:(long long)x;return 0;
}

static int a_cat(int ac,char **av){
    int any=0;
    if(ac<=1){unsigned char b[4096];long n;while((n=vibe_read(0,b,sizeof(b)))>0){if(a_write_all(1,b,(size_t)n))return 1;}return n<0?1:0;}
    for(int i=1;i<ac;i++){
        int fd=vibe_open(av[i],VM_O_READ);if(fd<0){a_err("cat",av[i]);any=1;continue;}
        unsigned char b[4096];long n;while((n=vibe_read((unsigned)fd,b,sizeof(b)))>0)if(a_write_all(1,b,(size_t)n)){any=1;break;}
        if(n<0){a_err("cat",av[i]);any=1;}vibe_close((unsigned)fd);
    }
    return any;
}
static void a_mode(char out[11],unsigned mode){
    const char *perm="rwx";out[0]=(mode&0170000u)==0040000u?'d':(mode&0170000u)==0120000u?'l':'-';
    for(unsigned k=0;k<9;k++)out[1+k]=(mode&(0400u>>k))?perm[k%3]:'-';out[10]=0;
}
static int a_ls(int ac,char **av){
    int lf=0,all=0;const char *path=".";int paths=0;
    for(int i=1;i<ac;i++){
        if(av[i][0]=='-'&&av[i][1]){for(const char *c=av[i]+1;*c;c++){if(*c=='l')lf=1;else if(*c=='a')all=1;else{vibe_printf("ls: unsupported option -%c\n",*c);return 2;}}}
        else{path=av[i];paths++;}
    }
    struct vm_stat st;if(vibe_stat(path,&st))return a_err("ls",path);
    if((st.mode&0170000u)!=0040000u){if(!lf){vibe_printf("%s\n",path);return 0;}char m[11];a_mode(m,st.mode);vibe_printf("%s %llu %s\n",m,(unsigned long long)st.size,path);return 0;}
    int fd=(int)vibe_open(path,VM_O_READ);if(fd<0)return a_err("ls",path);
    char name[64];int rc=0;
    for(;;){
        long n=vibe_readdir((unsigned)fd,name,sizeof(name));if(n<0){a_err("ls",path);rc=1;break;}if(!n)break;
        if((unsigned)n>=sizeof(name))continue;name[n]=0;
        if(name[0]=='.'&&(!all&&(name[1]==0||(name[1]=='.'&&name[2]==0))))continue;
        if(!lf){vibe_printf("%s\n",name);continue;}
        char full[64];if(a_join(full,sizeof(full),path,name)){vibe_printf("ls: path too long\n");rc=1;continue;}
        struct vm_stat cs;if(vibe_stat(full,&cs)){vibe_printf("%s\n",name);continue;}
        char m[11];a_mode(m,cs.mode);vibe_printf("%s %llu %s\n",m,(unsigned long long)cs.size,name);
    }
    vibe_close((unsigned)fd);return rc;
}
static int a_echo(int ac,char **av){
    int nl=1,start=1;if(ac>1&&a_streq(av[1],"-n")){nl=0;start=2;}
    for(int i=start;i<ac;i++){if(i>start)a_out(" ");a_out(av[i]);}
    if(nl)a_out("\n");return 0;
}
static int a_pwd(void){char b[64];if(!vibe_getcwd(b,sizeof(b)))return a_err("pwd",0);vibe_printf("%s\n",b);return 0;}
static int a_touch(int ac,char **av){
    int rc=0;if(ac<2){vibe_printf("usage: touch FILE...\n");return 2;}
    for(int i=1;i<ac;i++){struct vm_stat st;if(!vibe_lstat(av[i],&st))continue;if(vibe_errno!=2){a_err("touch",av[i]);rc=1;continue;}if(vibe_create(av[i],"",0)){a_err("touch",av[i]);rc=1;}}
    return rc;
}
static int a_mkdir_p(const char *path){
    char tmp[64];if(a_strlen(path)>=sizeof(tmp)){vibe_errno=36;return -1;}
    size_t n=a_strlen(path);for(size_t i=0;i<=n;i++){tmp[i]=path[i];if((tmp[i]=='/'&&i)||i==n){tmp[i]=0;if(tmp[0]){struct vm_stat st;if(vibe_stat(tmp,&st)||(st.mode&0170000u)!=0040000u){if(vibe_mkdir(tmp)&&vibe_errno!=17)return -1;}}if(i<n)tmp[i]='/';}}return 0;
}
static int a_mkdir(int ac,char **av){
    int pflag=0,start=1,rc=0;if(ac>1&&a_streq(av[1],"-p")){pflag=1;start=2;}
    if(start>=ac){vibe_printf("usage: mkdir [-p] DIR...\n");return 2;}
    for(int i=start;i<ac;i++){int r=pflag?a_mkdir_p(av[i]):vibe_mkdir(av[i]);if(r){a_err("mkdir",av[i]);rc=1;}}
    return rc;
}
static int a_rmdir(int ac,char **av){
    int rc=0;if(ac<2){vibe_printf("usage: rmdir DIR...\n");return 2;}
    for(int i=1;i<ac;i++)if(vibe_rmdir(av[i])){a_err("rmdir",av[i]);rc=1;}return rc;
}
static int a_rm_r(const char *path,int force){
    struct vm_stat st;if(vibe_lstat(path,&st)){if(force&&vibe_errno==2)return 0;a_err("rm",path);return 1;}
    if((st.mode&0170000u)!=0040000u){if(vibe_unlink(path)){if(force&&vibe_errno==2)return 0;a_err("rm",path);return 1;}return 0;}
    int fd=(int)vibe_open(path,VM_O_READ);if(fd<0){a_err("rm",path);return 1;}
    int rc=0;char name[64];
    for(;;){long n=vibe_readdir((unsigned)fd,name,sizeof(name));if(n<0){a_err("rm",path);rc=1;break;}if(!n)break;if((unsigned)n>=sizeof(name))continue;name[n]=0;if(a_streq(name,".")||a_streq(name,".."))continue;char child[64];if(a_join(child,sizeof(child),path,name)){vibe_printf("rm: path too long\n");rc=1;break;}if(a_rm_r(child,force))rc=1;}
    vibe_close((unsigned)fd);if(rc)return rc;if(vibe_rmdir(path)){a_err("rm",path);return 1;}return 0;
}
static int a_rm(int ac,char **av){
    int force=0,rec=0,start=1,rc=0;
    while(start<ac&&av[start][0]=='-'&&av[start][1]){for(const char *c=av[start]+1;*c;c++){if(*c=='f')force=1;else if(*c=='r'||*c=='R')rec=1;else{vibe_printf("rm: unsupported option\n");return 2;}}start++;}
    if(start>=ac){if(!force){vibe_printf("usage: rm [-f] [-r] FILE...\n");return 2;}return 0;}
    for(int i=start;i<ac;i++){struct vm_stat st;if(vibe_lstat(av[i],&st)){if(force&&vibe_errno==2)continue;a_err("rm",av[i]);rc=1;continue;}if((st.mode&0170000u)==0040000u){if(!rec){vibe_printf("rm: %s: is a directory\n",av[i]);rc=1;continue;}if(a_rm_r(av[i],force))rc=1;}else if(vibe_unlink(av[i])){if(force&&vibe_errno==2)continue;a_err("rm",av[i]);rc=1;}}
    return rc;
}
static int a_copy_file(const char *src,const char *dst){
    int in=(int)vibe_open(src,VM_O_READ);if(in<0)return a_err("cp",src);
    int out=(int)vibe_open_flags(dst,VM_O_WRITE|VM_O_CREATE|VM_O_TRUNC,0644);
    if(out<0){vibe_close((unsigned)in);return a_err("cp",dst);}
    unsigned char b[4096];long n;int rc=0;
    while((n=vibe_read((unsigned)in,b,sizeof(b)))>0){if(a_write_all((unsigned)out,b,(size_t)n)){a_err("cp",dst);rc=1;break;}}
    if(n<0){a_err("cp",src);rc=1;}
    if(vibe_close((unsigned)out))rc=1;vibe_close((unsigned)in);return rc;
}
static int a_cp_r(const char *src,const char *dst){
    struct vm_stat st;if(vibe_lstat(src,&st))return a_err("cp",src);
    if((st.mode&0170000u)!=0040000u)return a_copy_file(src,dst);
    if(vibe_mkdir(dst)&&vibe_errno!=17)return a_err("cp",dst);
    int fd=(int)vibe_open(src,VM_O_READ);if(fd<0)return a_err("cp",src);
    int rc=0;char name[64];
    for(;;){long n=vibe_readdir((unsigned)fd,name,sizeof(name));if(n<0){a_err("cp",src);rc=1;break;}if(!n)break;if((unsigned)n>=sizeof(name))continue;name[n]=0;if(a_streq(name,".")||a_streq(name,".."))continue;char s[64],d[64];if(a_join(s,sizeof(s),src,name)||a_join(d,sizeof(d),dst,name)){vibe_printf("cp: path too long\n");rc=1;continue;}if(a_cp_r(s,d))rc=1;}
    vibe_close((unsigned)fd);return rc;
}
static int a_cp(int ac,char **av){
    int rec=0,start=1;if(ac>1&&a_streq(av[1],"-r")){rec=1;start=2;}
    if(ac-start<2){vibe_printf("usage: cp [-r] SRC DST\n");return 2;}
    const char *src=av[start],*dst=av[start+1];struct vm_stat st;
    if(!vibe_lstat(src,&st)&&(st.mode&0170000u)==0040000u&&!rec){vibe_printf("cp: %s: is a directory\n",src);return 1;}
    struct vm_stat ds;if(!vibe_stat(dst,&ds)&&(ds.mode&0170000u)==0040000u){char full[64];if(a_join(full,sizeof(full),dst,a_base(src))){vibe_printf("cp: path too long\n");return 1;}if(!rec)return a_copy_file(src,full);return a_cp_r(src,full);}
    return rec?a_cp_r(src,dst):a_copy_file(src,dst);
}
static int a_mv(int ac,char **av){
    if(ac<3){vibe_printf("usage: mv SRC DST\n");return 2;}
    const char *src=av[1],*dst=av[2];struct vm_stat ds;
    if(!vibe_lstat(src,&ds)&&(ds.mode&0170000u)==0040000u){vibe_printf("mv: directory not supported\n");return 1;}
    char target[64];const char *to=dst;struct vm_stat st;
    if(!vibe_stat(dst,&st)&&(st.mode&0170000u)==0040000u){if(a_join(target,sizeof(target),dst,a_base(src))){vibe_printf("mv: path too long\n");return 1;}to=target;}
    if(!vibe_lstat(to,&st)){
        if((st.mode&0170000u)==0040000u){vibe_printf("mv: %s: is a directory\n",to);return 1;}
        if(vibe_unlink(to))return a_err("mv",to);
    }
    if(vibe_rename(src,to))return a_err("mv",src);
    return 0;
}
static int a_octal(const char *s,unsigned *out){unsigned v=0;int any=0;for(;*s;s++){if(*s<'0'||*s>'7')return -1;v=v*8+(unsigned)(*s-'0');any=1;if(v>0777)return -1;}if(!any)return -1;*out=v;return 0;}
static int a_symmode(const char *spec,unsigned old,unsigned *out){
    unsigned mode=old&0777;const char *p=spec;
    while(*p){unsigned who=0,explicit=0;while(*p=='u'||*p=='g'||*p=='o'||*p=='a'){explicit=1;if(*p=='u')who|=0700;else if(*p=='g')who|=0070;else if(*p=='o')who|=0007;else who|=0777;p++;}
        if(!explicit)who=0777;char op=*p++;if(op!='+'&&op!='-'&&op!='=')return -1;unsigned rwx=0;
        while(*p&&*p!=','){if(*p=='r')rwx|=4;else if(*p=='w')rwx|=2;else if(*p=='x')rwx|=1;else return -1;p++;}
        unsigned bits=((rwx<<6)|(rwx<<3)|rwx)&who;if(op=='+')mode|=bits;else if(op=='-')mode&=~bits;else mode=(mode&~who)|bits;
        if(*p==','){p++;if(!*p)return -1;}}
    *out=mode;return 0;
}
static int a_chmod(int ac,char **av){
    if(ac<3){vibe_printf("usage: chmod MODE FILE...\n");return 2;}
    unsigned octv=0;int is_oct=!a_octal(av[1],&octv),rc=0;
    for(int i=2;i<ac;i++){unsigned mode=octv;if(!is_oct){struct vm_stat st;if(vibe_stat(av[i],&st)){a_err("chmod",av[i]);rc=1;continue;}if(a_symmode(av[1],st.mode,&mode)){vibe_printf("chmod: invalid mode\n");return 2;}}
        if(vibe_chmod(av[i],mode)){a_err("chmod",av[i]);rc=1;}}
    return rc;
}
static int a_strstr_ci(const char *s,const char *pat,int icase){
    if(!*pat)return 1;size_t pn=a_strlen(pat);
    for(;*s;s++){size_t i=0;for(;i<pn&&s[i];i++){char a=s[i],b=pat[i];if(icase&&a>='A'&&a<='Z')a=(char)(a+32);if(icase&&b>='A'&&b<='Z')b=(char)(b+32);if(a!=b)break;}if(i==pn)return 1;}return 0;
}
static int a_grep_line(const char *line,unsigned len,const char *pat,int flags,unsigned no){
    unsigned i=0;for(;i<len&&i<4095;i++){}char tmp[4096];if(len>4095)len=4095;for(unsigned j=0;j<len;j++)tmp[j]=line[j];tmp[len]=0;
    int m=a_strstr_ci(tmp,pat,flags&1);if(flags&4)m=!m;if(!m)return 0;if(flags&8)return 1;
    if(flags&2)vibe_printf("%u:",no);a_write_all(1,tmp,len);a_out("\n");return 1;
}
static int a_grep(int ac,char **av){
    int flags=0,k=1;while(k<ac&&av[k][0]=='-'&&av[k][1]){if(a_streq(av[k],"--")){k++;break;}for(const char *c=av[k]+1;*c;c++){if(*c=='i')flags|=1;else if(*c=='n')flags|=2;else if(*c=='v')flags|=4;else if(*c=='c')flags|=8;else if(*c=='F'){}else{vibe_printf("grep: unsupported option\n");return 2;}}k++;}
    if(k>=ac){vibe_printf("usage: grep [-inv c] PATTERN [FILE]\n");return 2;}
    const char *pat=av[k++];int files=ac-k;int rc=0;
    if(files==0){unsigned char *buf;size_t len;if(a_slurp(0,&buf,&len,8u*1024*1024))return a_err("grep",0);unsigned count=0,no=0;for(size_t i=0;i<len;){size_t e=i;while(e<len&&buf[e]!='\n')e++;no++;if(a_grep_line((char*)buf+i,(unsigned)(e-i),pat,flags,no)){if(flags&8)count++;}i=e<len?e+1:e;}if(flags&8)vibe_printf("%u\n",count);vibe_free(buf);return 0;}
    for(int fi=k;fi<ac;fi++){unsigned char *buf;size_t len;if(a_slurp(av[fi],&buf,&len,8u*1024*1024)){a_err("grep",av[fi]);rc=1;continue;}unsigned count=0,no=0;for(size_t i=0;i<len;){size_t e=i;while(e<len&&buf[e]!='\n')e++;no++;if(a_grep_line((char*)buf+i,(unsigned)(e-i),pat,flags,no)){if(flags&8)count++;}i=e<len?e+1:e;}if(flags&8)vibe_printf("%u\n",count);vibe_free(buf);}
    return rc;
}
static int a_head_tail(const char *who,int ac,char **av,int tail){
    unsigned long long n=10;int k=1;if(k<ac&&a_streq(av[k],"-n")&&k+1<ac){if(a_parse_uint(av[k+1],&n)){vibe_printf("%s: invalid count\n",who);return 2;}k+=2;}
    const char *path=0;if(k<ac)path=av[k];
    unsigned char *buf;size_t len;if(a_slurp(path,&buf,&len,8u*1024*1024))return a_err(who,path);
    if(!tail){size_t at=0;unsigned long long line=0;while(at<len&&line<n){while(at<len&&buf[at]!='\n')at++;if(at<len)at++;line++;}a_write_all(1,buf,at);}
    else{if(n==0){vibe_free(buf);return 0;}size_t end=len;if(end&&buf[end-1]=='\n')end--;unsigned long long count=0,start=0;for(size_t i=end;i>0;i--){if(buf[i-1]=='\n'){count++;if(count==n){start=i;break;}}if(i==1){}}if(len==0)start=0;a_write_all(1,buf+start,len-start);}
    vibe_free(buf);return 0;
}
static int a_wc(int ac,char **av){
    int flags=0,k=1;while(k<ac&&av[k][0]=='-'&&av[k][1]){for(const char *c=av[k]+1;*c;c++){if(*c=='l')flags|=1;else if(*c=='w')flags|=2;else if(*c=='c')flags|=4;else{vibe_printf("wc: unsupported option\n");return 2;}}k++;}
    if(!flags)flags=7;const char *path=k<ac?av[k]:0;unsigned char *buf;size_t len;if(a_slurp(path,&buf,&len,64u*1024*1024))return a_err("wc",path);
    unsigned long long words=0,lines=0;int inword=0;for(size_t i=0;i<len;i++){unsigned char c=buf[i];int sp=c==' '||c=='\n'||c=='\t'||c=='\r'||c=='\v'||c=='\f';if(!sp&&!inword)words++;inword=!sp;if(c=='\n')lines++;}
    int first=1;if(flags&1){vibe_printf("%llu",lines);first=0;}if(flags&2){vibe_printf("%s%llu",first?"":" ",words);first=0;}if(flags&4){vibe_printf("%s%llu",first?"":" ",(unsigned long long)len);first=0;}vibe_printf(" %s\n",path?path:"-");vibe_free(buf);return 0;
}
struct a_line { unsigned start,len; };
static int a_cmp_lines(const unsigned char *buf,const struct a_line *x,const struct a_line *y){
    unsigned n=x->len<y->len?x->len:y->len;int c=0;for(unsigned i=0;i<n;i++){if(buf[x->start+i]!=buf[y->start+i]){c=(int)buf[x->start+i]-(int)buf[y->start+i];break;}}if(!c)c=(int)x->len-(int)y->len;return c;
}
static int a_sort_uniq(const char *who,int ac,char **av,int uniq){
    int rev=0,unique=0,k=1;if(k<ac&&av[k][0]=='-'&&av[k][1]){for(const char *c=av[k]+1;*c;c++){if(*c=='r'&&!uniq)rev=1;else if(*c=='u'&&!uniq)unique=1;else{vibe_printf("%s: unsupported option\n",who);return 2;}}k++;}
    const char *path=k<ac?av[k]:0;unsigned char *buf;size_t len;if(a_slurp(path,&buf,&len,8u*1024*1024))return a_err(who,path);
    size_t cap=1024,n=0;struct a_line *ls=(struct a_line*)vibe_malloc(cap*sizeof(*ls));if(!ls){vibe_free(buf);return 1;}
    for(size_t at=0;at<len;){size_t e=at;while(e<len&&buf[e]!='\n')e++;if(n==cap){cap*=2;struct a_line *nl=(struct a_line*)vibe_realloc(ls,cap*sizeof(*ls));if(!nl){vibe_free(ls);vibe_free(buf);return 1;}ls=nl;}ls[n++]=(struct a_line){(unsigned)at,(unsigned)(e-at)};at=e<len?e+1:e;}
    if(!uniq){for(size_t gap=n/2;gap>0;gap/=2)for(size_t i=gap;i<n;i++){struct a_line t=ls[i];size_t j=i;while(j>=gap){int c=a_cmp_lines(buf,&ls[j-gap],&t);if(rev?c<0:c>0){ls[j]=ls[j-gap];j-=gap;}else break;}ls[j]=t;}}
    for(size_t i=0;i<n;i++){
        if((unique||uniq)&&i){if(a_cmp_lines(buf,&ls[i-1],&ls[i])==0)continue;}
        a_write_all(1,buf+ls[i].start,ls[i].len);a_out("\n");
    }
    vibe_free(ls);vibe_free(buf);return 0;
}
static int a_parse_range(const char *s,unsigned *first,unsigned *last){
    char tmp[32];size_t n=a_strlen(s);if(n>=sizeof(tmp))return -1;memcpy(tmp,s,n+1);char *d=strchr(tmp,'-');*last=0;
    if(d){*d=0;if(d[1]){if(a_parse_uint(d+1,(unsigned long long*)last))return -1;}}
    if(a_parse_uint(tmp,(unsigned long long*)first)||!*first)return -1;if(!*last)*last=*first;if(*last<*first)return -1;return 0;
}
static int a_cut(int ac,char **av){
    unsigned field=0,first=0,last=0;char delim='\t';int chars=0,k=1;
    while(k<ac&&av[k][0]=='-'&&av[k][1]){
        if(a_streq(av[k],"-d")){if(++k>=ac||a_strlen(av[k])!=1)return 2;delim=av[k++][0];}
        else if(a_streq(av[k],"-f")){if(++k>=ac||a_parse_uint(av[k++],(unsigned long long*)&field)||!field)return 2;}
        else if(a_streq(av[k],"-c")){if(++k>=ac||a_parse_range(av[k++],&first,&last))return 2;chars=1;}
        else {vibe_printf("cut: unsupported option\n");return 2;}
    }
    if((!chars&&!field)||k>=ac+1){vibe_printf("usage: cut -d X -f N | -c A-B FILE\n");return 2;}
    const char *path=k<ac?av[k]:0;unsigned char *buf;size_t len;if(a_slurp(path,&buf,&len,8u*1024*1024))return a_err("cut",path);
    for(size_t i=0;i<len;){
        size_t e=i;while(e<len&&buf[e]!='\n')e++;
        if(chars){size_t s=i+first-1,fin=e<len&&buf[e]=='\n'?e:e;size_t stop=last<fin-i?i+last:fin;if(s<stop)a_write_all(1,buf+s,stop-s);a_out("\n");}
        else {unsigned f=1;size_t start=i;int done=0;for(size_t j=i;j<=e;j++){if(j==e||buf[j]==delim){if(f==field){a_write_all(1,buf+start,j-start);a_out("\n");done=1;break;}f++;start=j+1;} }if(!done){a_write_all(1,buf+i,e-i);a_out("\n");}}
        i=e<len?e+1:e;
    }
    vibe_free(buf);return 0;
}
static int a_tr(int ac,char **av){
    int del=0,k=1;if(k<ac&&a_streq(av[k],"-d")){del=1;k++;}
    if(k>=ac||(!del&&k+1>=ac)){vibe_printf("usage: tr [-d] SET1 [SET2]\n");return 2;}
    const char *s1=av[k++];const char *s2=del?0:(k<ac?av[k]:0);
    const char *path=k+(del?0:1)<ac?av[k+(del?0:1)]:0;unsigned char *buf;size_t len;if(a_slurp(path,&buf,&len,8u*1024*1024))return a_err("tr",path);
    unsigned char set1[256],set2[256];int n1=0,n2=0;
    for(const char *q=s1;*q;){unsigned char ch=(unsigned char)*q++;if(*q=='-'&&q[1]){q++;unsigned char z=(unsigned char)*q++;if(z<ch||n1>255-(int)(z-ch+1)){vibe_free(buf);return 2;}for(unsigned a=ch;a<=z;a++)set1[n1++]=(unsigned char)a;}else{if(n1>=256){vibe_free(buf);return 2;}set1[n1++]=ch;}}
    if(s2)for(const char *q=s2;*q;){unsigned char ch=(unsigned char)*q++;if(*q=='-'&&q[1]){q++;unsigned char z=(unsigned char)*q++;if(z<ch||n2>255-(int)(z-ch+1)){vibe_free(buf);return 2;}for(unsigned a=ch;a<=z;a++)set2[n2++]=(unsigned char)a;}else{if(n2>=256){vibe_free(buf);return 2;}set2[n2++]=ch;}}
    unsigned char out[4096];size_t on=0;
    for(size_t i=0;i<len;i++){unsigned char c=buf[i];int j=0;while(j<n1&&set1[j]!=c)j++;if(j<n1){if(del)continue;if(n2)c=set2[j<n2?j:n2-1];}out[on++]=c;if(on==sizeof(out)){a_write_all(1,out,on);on=0;}}
    if(on)a_write_all(1,out,on);vibe_free(buf);return 0;
}
static int a_tee(int ac,char **av){
    int append=ac>1&&a_streq(av[1],"-a");int start=append?2:1;if(start>=ac){vibe_printf("usage: tee [-a] FILE...\n");return 2;}
    int fd=(int)vibe_open_flags(av[start],VM_O_WRITE|VM_O_CREATE|(append?VM_O_APPEND:VM_O_TRUNC),0644);
    if(fd<0)return a_err("tee",av[start]);
    unsigned char b[4096];long n;int rc=0;while((n=vibe_read(0,b,sizeof(b)))>0){if(a_write_all(1,b,(size_t)n)){rc=1;break;}if(a_write_all((unsigned)fd,b,(size_t)n)){a_err("tee",av[start]);rc=1;break;}}
    if(n<0)rc=1;if(vibe_close((unsigned)fd))rc=1;return rc;
}
static void a_date_print(unsigned long long sec){
    unsigned long long days=sec/86400,rem=sec%86400;unsigned h=(unsigned)(rem/3600),m=(unsigned)((rem%3600)/60),s=(unsigned)(rem%60);
    long z=(long)days+719468;unsigned era=(unsigned)((z>=0?z:z-146096)/146097);unsigned doe=(unsigned)(z-(long)era*146097);unsigned yoe=(doe-doe/1460+doe/36524-doe/146096)/365;unsigned y=yoe+era*400;unsigned doy=doe-(365*yoe+yoe/4-yoe/100);unsigned mp=(5*doy+2)/153;unsigned d=doy-(153*mp+2)/5+1;unsigned mo=mp<10?mp+3:mp-9;if(mo<=2)y++;
    vibe_printf("%04u-%02u-%02u %02u:%02u:%02u UTC\n",y,mo,d,h,m,s);
}
static int a_date(void){struct vm_time t={0};if(vibe_clock_get(VM_CLOCK_REALTIME,&t))return a_err("date",0);a_date_print(t.seconds);return 0;}
static int a_sleep(int ac,char **av){
    if(ac<2){vibe_printf("usage: sleep SECONDS\n");return 2;}
    unsigned long long whole=0,frac=0;int dot=0,fd=0;for(const char *p=av[1];*p;p++){if(*p=='.'&&!dot){dot=1;continue;}if(*p<'0'||*p>'9'){vibe_printf("sleep: invalid number\n");return 2;}if(!dot)whole=whole*10+(unsigned)(*p-'0');else if(fd<9){frac=frac*10+(unsigned)(*p-'0');fd++;}}
    while(fd<9){frac*=10;fd++;}if(vibe_nanosleep(whole*1000000000ULL+frac))return 1;return 0;
}
static int a_seq(int ac,char **av){
    long long a=1,b=1,e=0;if(ac==2){if(a_parse_ll(av[1],&e))return 2;}else if(ac==3){if(a_parse_ll(av[1],&a)||a_parse_ll(av[2],&e))return 2;}else if(ac==4){if(a_parse_ll(av[1],&a)||a_parse_ll(av[2],&b)||a_parse_ll(av[3],&e))return 2;}else{vibe_printf("usage: seq [FIRST [STEP]] LAST\n");return 2;}
    if(!b)return 1;for(long long v=a;b>0?v<=e:v>=e;v+=b){vibe_printf("%lld\n",v);if(v>1000000000LL||v<-1000000000LL)break;}return 0;
}
static int a_basename(int ac,char **av){
    if(ac<2){vibe_printf("usage: basename PATH\n");return 2;}const char *p=av[1];size_t e=a_strlen(p);while(e>1&&p[e-1]=='/')e--;size_t b=e;while(b>0&&p[b-1]!='/')b--;if(!b&&!e)b=0;a_write_all(1,p+b,e-b);a_out("\n");return 0;
}
static int a_dirname(int ac,char **av){
    if(ac<2){vibe_printf("usage: dirname PATH\n");return 2;}const char *p=av[1];size_t e=a_strlen(p);while(e>1&&p[e-1]=='/')e--;size_t b=e;while(b>0&&p[b-1]!='/')b--;if(b==0){a_out(".\n");return 0;}while(b>1&&p[b-1]=='/')b--;a_write_all(1,p,b);a_out("\n");return 0;
}
static int a_printf(int ac,char **av){
    if(ac<2)return 0;const char *f=av[1];int ai=2;
    for(;*f;f++){
        if(*f=='\\'&&f[1]){f++;if(*f=='n')a_out("\n");else if(*f=='t')a_out("\t");else if(*f=='r')a_out("\r");else if(*f=='\\')a_out("\\");else a_write_all(1,f,1);}
        else if(*f=='%'&&f[1]){f++;if(*f=='s'){if(ai<ac)a_out(av[ai++]);}else if(*f=='d'||*f=='u'){if(ai<ac){long long v;if(a_parse_ll(av[ai++],&v))v=0;if(*f=='d')vibe_printf("%lld",v);else vibe_printf("%llu",(unsigned long long)v);}}else if(*f=='%')a_out("%");else a_write_all(1,f,1);}
        else a_write_all(1,f,1);
    }
    return 0;
}
static int a_env_print(const char *name){
    if(!vibe_environ)return 0;
    for(char **p=vibe_environ;*p;p++){
        if(!name||!*name){vibe_printf("%s\n",*p);continue;}
        size_t n=a_strlen(name),i=0;while(i<n&&(*p)[i]&&(*p)[i]==name[i])i++;if(i==n&&(*p)[i]=='='){vibe_printf("%s\n",*p+i+1);return 0;}
    }
    return name&&*name?1:0;
}
static int a_which(int ac,char **av){
    if(ac<2){vibe_printf("usage: which COMMAND\n");return 2;}
    const char *name=av[1];if(strchr(name,'/')){struct vm_stat st;if(!vibe_stat(name,&st)&&(st.mode&0170000u)==0100000u){vibe_printf("%s\n",name);return 0;}return 1;}
    const char *path=vibe_getenv("PATH");if(!path)path="/bin:/sbin:/usr/bin:/disk:/disk/bin";
    const char *p=path;char cand[64];
    while(*p){const char *e=p;while(*e&&*e!=':')e++;char dir[64];size_t dn=(size_t)(e-p);if(dn&&dn<sizeof(dir)){for(size_t i=0;i<dn;i++)dir[i]=p[i];dir[dn]=0;if(!a_join(cand,sizeof(cand),dir,name)){struct vm_stat st;if(!vibe_stat(cand,&st)&&(st.mode&0170000u)==0100000u){vibe_printf("%s\n",cand);return 0;}}}
        if(!*e)break;p=e+1;}
    vibe_printf("which: %s not found\n",name);return 1;
}
static int a_stat(int ac,char **av){
    int rc=0;if(ac<2){vibe_printf("usage: stat FILE...\n");return 2;}
    for(int i=1;i<ac;i++){struct vm_stat st;if(vibe_lstat(av[i],&st)){a_err("stat",av[i]);rc=1;continue;}char m[11];a_mode(m,st.mode);vibe_printf("%s %s size=%llu inode=%llu mode=%04o uid=%u gid=%u\n",m,av[i],(unsigned long long)st.size,(unsigned long long)st.inode,st.mode,st.uid,st.gid);}
    return rc;
}
static int a_free(void){long r=a_raw(48,0,0,0);if(r<0)return 1;vibe_printf("VM pool free bytes: %ld (%ld MiB)\n",r,r>>20);return 0;}
static int a_df(void){
    long mounted=a_raw(49,0,0,0);if(mounted<=0){a_out("no disk mounted\n");return 1;}
    long bs=a_raw(49,2,0,0),blocks=a_raw(49,3,0,0),freeb=a_raw(49,7,0,0),hits=a_raw(49,4,0,0),misses=a_raw(49,5,0,0);
    vibe_printf("/disk total bytes: %lld free bytes: %lld cache hits: %ld misses: %ld\n",(long long)bs*blocks,(long long)bs*freeb,hits,misses);return 0;
}
static int a_ps(void){a_out("TID STATE\n");for(unsigned i=0;i<32;i++){long v=a_raw(47,i,0,0);if(v<0)break;if(v>0)vibe_printf("%u %ld\n",i+1,v);}return 0;}
static int a_sync(void){long r=a_raw(50,0,0,0);if(r<0)return a_err("sync",0);a_out("sync OK\n");return 0;}
static int a_uname(void){a_out("VibeMach ARM64\n");return 0;}
static int a_uptime(void){struct vm_time t={0};if(vibe_clock_get(VM_CLOCK_MONOTONIC,&t))return 1;vibe_printf("%llu seconds\n",(unsigned long long)t.seconds);return 0;}
static int a_coreutils_run(const char *cmd,int ac,char **av){
    if(a_streq(cmd,"ls"))return a_ls(ac,av);
    if(a_streq(cmd,"cat"))return a_cat(ac,av);
    if(a_streq(cmd,"echo"))return a_echo(ac,av);
    if(a_streq(cmd,"pwd"))return a_pwd();
    if(a_streq(cmd,"touch"))return a_touch(ac,av);
    if(a_streq(cmd,"mkdir"))return a_mkdir(ac,av);
    if(a_streq(cmd,"rmdir"))return a_rmdir(ac,av);
    if(a_streq(cmd,"rm"))return a_rm(ac,av);
    if(a_streq(cmd,"cp"))return a_cp(ac,av);
    if(a_streq(cmd,"mv"))return a_mv(ac,av);
    if(a_streq(cmd,"chmod"))return a_chmod(ac,av);
    if(a_streq(cmd,"grep"))return a_grep(ac,av);
    if(a_streq(cmd,"head"))return a_head_tail("head",ac,av,0);
    if(a_streq(cmd,"tail"))return a_head_tail("tail",ac,av,1);
    if(a_streq(cmd,"wc"))return a_wc(ac,av);
    if(a_streq(cmd,"sort"))return a_sort_uniq("sort",ac,av,0);
    if(a_streq(cmd,"uniq"))return a_sort_uniq("uniq",ac,av,1);
    if(a_streq(cmd,"cut"))return a_cut(ac,av);
    if(a_streq(cmd,"tr"))return a_tr(ac,av);
    if(a_streq(cmd,"tee"))return a_tee(ac,av);
    if(a_streq(cmd,"date"))return a_date();
    if(a_streq(cmd,"sleep"))return a_sleep(ac,av);
    if(a_streq(cmd,"seq"))return a_seq(ac,av);
    if(a_streq(cmd,"basename"))return a_basename(ac,av);
    if(a_streq(cmd,"dirname"))return a_dirname(ac,av);
    if(a_streq(cmd,"printf"))return a_printf(ac,av);
    if(a_streq(cmd,"env"))return a_env_print(0);
    if(a_streq(cmd,"printenv"))return a_env_print(ac>1?av[1]:"");
    if(a_streq(cmd,"which"))return a_which(ac,av);
    if(a_streq(cmd,"stat"))return a_stat(ac,av);
    if(a_streq(cmd,"free"))return a_free();
    if(a_streq(cmd,"df"))return a_df();
    if(a_streq(cmd,"ps"))return a_ps();
    if(a_streq(cmd,"sync"))return a_sync();
    if(a_streq(cmd,"uname"))return a_uname();
    if(a_streq(cmd,"uptime"))return a_uptime();
    if(a_streq(cmd,"true"))return 0;
    if(a_streq(cmd,"false"))return 1;
    if(a_streq(cmd,"clear")){a_out("\033[2J\033[H");return 0;}
    if(a_streq(cmd,"reset")){a_out("\033[0m\033[2J\033[H");return 0;}
    if(a_streq(cmd,"id")){a_out("uid=1000 gid=1000(root)\n");return 0;}
    if(a_streq(cmd,"whoami")){a_out("root\n");return 0;}
    if(a_streq(cmd,"hostname")){a_out("vibemach\n");return 0;}
    if(a_streq(cmd,"more")||a_streq(cmd,"less")){a_cat(ac,av);return 0;}
    return -1;
}
#endif
