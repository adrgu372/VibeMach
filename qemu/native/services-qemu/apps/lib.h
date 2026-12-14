#ifndef U_LIB_H
#define U_LIB_H
#include <stdint.h>
#include <stddef.h>
static inline long call(unsigned n,uint64_t a,uint64_t b,uint64_t c){register uint64_t x0 asm("x0")=a,x1 asm("x1")=b,x2 asm("x2")=c,x8 asm("x8")=n;asm volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory");return (long)x0;}
static inline unsigned slen(const char *s){unsigned n=0;while(s[n])n++;return n;}
static inline int eq(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static inline long open(const char *p,unsigned f){return call(40,(uintptr_t)p,f,0);}
static inline long close(unsigned f){return call(41,f,0,0);}
static inline long read(unsigned f,void *b,unsigned n){return call(42,f,(uintptr_t)b,n);}
static inline long write(unsigned f,const void *b,unsigned n){return call(43,f,(uintptr_t)b,n);}
static inline long seek(unsigned f,long off,unsigned w){return call(44,f,(uint64_t)off,w);}
static inline long readdir(unsigned f,char *b,unsigned n){return call(45,f,(uintptr_t)b,n);}
static inline long fsync(unsigned f){return call(51,f,0,0);}
static inline long sync(void){return call(50,0,0,0);}
static inline long spawn(const char *p){return call(46,(uintptr_t)p,0,0);}
static inline long wait(long h){return call(32,(uint64_t)h,0,0);}
static inline void sleep(unsigned t){call(6,t,0,0);}
static inline void print(const char *s){write(1,s,slen(s));}
static inline void number(long n){char b[24];unsigned i=0;uint64_t u;if(n<0){print("-");u=0-(uint64_t)n;}else u=n;do{b[i++]=(char)('0'+u%10);u/=10;}while(u);while(i)write(1,&b[--i],1);}
static inline void result(long n){if(n<0){print("error ");number(n);print("\n");}}
static inline __attribute__((noreturn)) void exit(int n){call(0,n,0,0);for(;;){}}
static inline void cat(const char *p){long f=open(p,1);if(f<0){result(f);return;}char b[128];long n;while((n=read((unsigned)f,b,sizeof(b)))>0)write(1,b,(unsigned)n);result(n);close((unsigned)f);}
#endif
