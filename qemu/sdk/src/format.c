#include "vibe/libc.h"
#include <limits.h>
struct output {char *buf;size_t cap,n;int error;};
static void emit(struct output *o,char c){if(o->n==INT_MAX){o->error=1;return;}if(o->cap&&o->n<o->cap-1)o->buf[o->n]=c;o->n++;}
static void pad(struct output *o,char c,unsigned n){while(n--)emit(o,c);}
static void number(struct output *o,uint64_t v,unsigned base,unsigned upper,unsigned width,unsigned zeros,unsigned neg,unsigned ptr){char digits[32];unsigned n=0;const char *table=upper?"0123456789ABCDEF":"0123456789abcdef";do{digits[n++]=table[v%base];v/=base;}while(v);unsigned prefix=neg+2*ptr,fill=width>n+prefix?width-n-prefix:0;if(!zeros)pad(o,' ',fill);if(neg)emit(o,'-');if(ptr){emit(o,'0');emit(o,'x');}if(zeros)pad(o,'0',fill);while(n)emit(o,digits[--n]);}
int vibe_vsnprintf(char *buf,size_t cap,const char *fmt,va_list args){if((cap&&!buf)||!fmt){vibe_errno=22;return -1;}struct output o={buf,cap,0,0};while(*fmt&&!o.error){char c=*fmt++;if(c!='%'){emit(&o,c);continue;}unsigned zero=0,width=0,len=0;if(*fmt=='0'){zero=1;fmt++;}while(*fmt>='0'&&*fmt<='9'){unsigned d=(unsigned)(*fmt++-'0');if(width>4096||(width==4096&&d)){o.error=1;break;}width=width*10+d;}if(o.error||width>4096){o.error=1;break;}if(*fmt=='l'){len=1;fmt++;if(*fmt=='l'){len=2;fmt++;}}else if(*fmt=='z'){len=3;fmt++;}c=*fmt;if(!c){o.error=1;break;}fmt++;
 if(c=='%'&&!len){emit(&o,'%');continue;}if(c=='c'&&!len){if(width>1)pad(&o,' ',width-1);emit(&o,(char)va_arg(args,int));continue;}if(c=='s'&&!len){const char *s=va_arg(args,const char*);if(!s)s="(null)";size_t n=strlen(s);if(width>n)pad(&o,' ',width-(unsigned)n);while(*s&&!o.error)emit(&o,*s++);continue;}
 if(c=='p'&&!len){number(&o,(uintptr_t)va_arg(args,void*),16,0,width,zero,0,1);continue;}
 if(c=='d'||c=='i'){int64_t n=len==1?va_arg(args,long):len==2?va_arg(args,long long):len==3?va_arg(args,ptrdiff_t):va_arg(args,int);number(&o,n<0?0-(uint64_t)n:(uint64_t)n,10,0,width,zero,n<0,0);continue;}
 if(c=='u'||c=='x'||c=='X'){uint64_t n=len==1?va_arg(args,unsigned long):len==2?va_arg(args,unsigned long long):len==3?va_arg(args,size_t):va_arg(args,unsigned int);number(&o,n,c=='u'?10:16,c=='X',width,zero,0,0);continue;}o.error=1;
 }if(cap)buf[o.n<cap?o.n:cap-1]=0;if(o.error){vibe_errno=22;return -1;}return (int)o.n;}
int vibe_snprintf(char *b,size_t n,const char *f,...){va_list a;va_start(a,f);int rc=vibe_vsnprintf(b,n,f,a);va_end(a);return rc;}
int vibe_printf(const char *f,...){char b[512];va_list a;va_start(a,f);int rc=vibe_vsnprintf(b,sizeof(b),f,a);va_end(a);if(rc<0)return rc;if((unsigned)rc>=sizeof(b)){vibe_errno=7;return -1;}for(unsigned pos=0;pos<(unsigned)rc;){long n=vibe_write(1,b+pos,(unsigned)rc-pos);if(n<=0){if(!n)vibe_errno=5;return -1;}pos+=(unsigned)n;}return rc;}
