/* SPDX-License-Identifier: GPL-3.0-only */
/* Native standalone utilities. No host commands, BusyBox or Linux ABI. */
#include "vibe/libc.h"
#include "pkg-sha256.h"
#ifndef VIBEUTILS_HOST_TEST
#include "coreutils.h"
#endif
#define U_PATH 64u
static int u_error(const char *p){vibe_printf("%s: error %d\n",p,vibe_errno);return 1;}
static int u_regular(const char *path){struct vm_stat st;if(vibe_stat(path,&st))return 0;if((st.mode&0170000u)!=0100000u){vibe_errno=22;return 0;}return 1;}
static int u_hash(const char *path){if(!u_regular(path))return u_error(path);long f=vibe_open(path,VM_O_READ);if(f<0)return u_error(path);struct pkg_sha256 hash;pkg_sha_init(&hash);uint8_t b[1024],digest[32];long n;while((n=vibe_read((unsigned)f,b,sizeof(b)))>0)pkg_sha_add(&hash,b,(size_t)n);int err=vibe_errno;int r=(int)vibe_close((unsigned)f);if(n<0){vibe_errno=err;return u_error(path);}if(r<0)return u_error(path);pkg_sha_finish(&hash,digest);char out[65];const char *hex="0123456789abcdef";for(unsigned i=0;i<32;i++){out[i*2]=hex[digest[i]>>4];out[i*2+1]=hex[digest[i]&15];}out[64]=0;return vibe_printf("%s  %s\n",out,path)<0?1:0;}
static long u_fill(unsigned fd,uint8_t *b,unsigned max){unsigned at=0;while(at<max){long n=vibe_read(fd,b+at,max-at);if(n<0)return n;if(!n)break;at+=(unsigned)n;}return (long)at;}
static int u_cmp(const char *a,const char *b,int quiet){if(!u_regular(a)){u_error(a);return 2;}if(!u_regular(b)){u_error(b);return 2;}long fa=vibe_open(a,VM_O_READ);if(fa<0){u_error(a);return 2;}long fb=vibe_open(b,VM_O_READ);if(fb<0){int err=vibe_errno;vibe_close((unsigned)fa);vibe_errno=err;u_error(b);return 2;}uint8_t x[1024],y[1024];uint64_t total=0;int rc=0;for(;;){long n=u_fill((unsigned)fa,x,sizeof(x));if(n<0){u_error(a);rc=2;break;}long m=u_fill((unsigned)fb,y,sizeof(y));if(m<0){u_error(b);rc=2;break;}unsigned len=(unsigned)(n<m?n:m),i=0;while(i<len&&x[i]==y[i])i++;if(i<len){if(!quiet)vibe_printf("Files differ at byte %llu\n",(unsigned long long)(total+i+1));rc=1;break;}if(n!=m){if(!quiet)vibe_printf("EOF on %s at byte %llu\n",n<m?a:b,(unsigned long long)(total+len));rc=1;break;}if(!n)break;total+=(unsigned)n;}int ra=(int)vibe_close((unsigned)fa),rb=(int)vibe_close((unsigned)fb);if(ra||rb)return 2;return rc;}
/* Iterative wildcard matching with one backtrack position, no recursive
 * exponential matcher. Supports literal bytes, '*' and '?' only. */
static int u_match(const char *s,const char *pattern){const char *star=0,*retry=0;while(*s){if(*pattern=='*'){star=pattern++;retry=s;}else if(*pattern=='?'||*s==*pattern){s++;pattern++;}else if(star){pattern=star+1;s=++retry;}else return 0;}while(*pattern=='*')pattern++;return !*pattern;}
static int u_join(char out[U_PATH],const char *dir,const char *name){size_t n=strlen(dir),m=strlen(name);unsigned sep=n&&dir[n-1]!='/';if(!n||!m||n+sep+m>=U_PATH||strchr(name,'/')||!strcmp(name,".")||!strcmp(name,".."))return -1;memcpy(out,dir,n);if(sep)out[n++]='/';memcpy(out+n,name,m+1);return 0;}
static unsigned visits;
static int u_find(const char *path,const char *pattern,unsigned depth){if(++visits>64){vibe_printf("find: traversal limit reached\n");return 1;}struct vm_stat st;if(vibe_lstat(path,&st))return u_error(path);const char *base=strrchr(path,'/');base=base&&base[1]?base+1:path;if(!pattern||u_match(base,pattern))if(vibe_printf("%s\n",path)<0)return 1;if((st.mode&0170000u)!=0040000u)return 0;if(depth>=7){vibe_printf("find: depth limit at %s\n",path);return 1;}long fd=vibe_open(path,VM_O_READ);if(fd<0)return u_error(path);char name[U_PATH],child[U_PATH];long n;int rc=0;while((n=vibe_readdir((unsigned)fd,name,sizeof(name)))>0){if((unsigned)n>=sizeof(name)){rc=1;break;}name[n]=0;if(!strcmp(name,".")||!strcmp(name,".."))continue;if(u_join(child,path,name)){vibe_printf("find: path limit under %s\n",path);rc=1;break;}if(u_find(child,pattern,depth+1))rc=1;if(visits>=64){rc=1;break;}}if(n<0){u_error(path);rc=1;}if(vibe_close((unsigned)fd))rc=1;return rc;}
#ifdef VIBEUTILS_HOST_TEST
int main(int argc,char **argv,char **env){(void)argc;(void)argv;(void)env;return 0;}
#else
int main(int argc,char **argv,char **env){
    (void)env;
    const char *base=a_base(argv[0]);
    int direct=!a_streq(base,"vibeutils")&&!a_streq(base,"vibeutils.elf")&&!a_streq(base,"app-vibeutils.elf");
    if(argc<1)goto usage;
    const char *cmd=direct?base:(argc>1?argv[1]:0);
    if(!cmd)goto usage;
    if(direct){
        int rc=a_coreutils_run(cmd,argc,argv);
        if(rc>=0)return rc;
        goto usage;
    }
    if(!a_streq(cmd,"find")&&!a_streq(cmd,"sha256sum")&&!a_streq(cmd,"cmp")){
        int rc=a_coreutils_run(cmd,argc-1,argv+1);
        if(rc>=0)return rc;
        goto usage;
    }
    const int ac=argc-1;char **av=argv+1;
    if(a_streq(cmd,"sha256sum")&&ac>=2){int rc=0;for(int i=1;i<ac;i++)if(u_hash(av[i]))rc=1;return rc;}
    if(a_streq(cmd,"cmp")){int q=ac==4&&!strcmp(av[1],"-s");if(ac==3||q)return u_cmp(av[q?2:1],av[q?3:2],q);}
    if(a_streq(cmd,"find")&&(ac==2||(ac==4&&!strcmp(av[2],"-name")))){visits=0;return u_find(av[1],ac==4?av[3]:0,0);}
usage:vibe_printf("usage: find PATH [-name PATTERN] | sha256sum FILE... | cmp [-s] A B\n");return 2;
}
#endif
