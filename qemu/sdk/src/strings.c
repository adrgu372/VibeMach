#include "vibe/libc.h"
size_t strlen(const char *s){size_t n=0;while(s[n])n++;return n;}
int strcmp(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return (unsigned char)*a-(unsigned char)*b;}
void *memcpy(void *dst,const void *src,size_t n){unsigned char *d=dst;const unsigned char *s=src;for(size_t i=0;i<n;i++)d[i]=s[i];return dst;}
void *memmove(void *dst,const void *src,size_t n){unsigned char *d=dst;const unsigned char *s=src;if((uintptr_t)d>(uintptr_t)s&&(uintptr_t)d-(uintptr_t)s<n){while(n){n--;d[n]=s[n];}}else for(size_t i=0;i<n;i++)d[i]=s[i];return dst;}
void *memset(void *dst,int c,size_t n){unsigned char *d=dst;for(size_t i=0;i<n;i++)d[i]=(unsigned char)c;return dst;}
int memcmp(const void *a,const void *b,size_t n){const unsigned char *x=a,*y=b;for(size_t i=0;i<n;i++)if(x[i]!=y[i])return x[i]-y[i];return 0;}

size_t strnlen(const char *s,size_t max){size_t n=0;while(n<max&&s[n])n++;return n;}
char *strcpy(char *d,const char *s){char *r=d;while((*d++=*s++)){}return r;}
char *strchr(const char *s,int c){unsigned char k=(unsigned char)c;for(;;s++){if((unsigned char)*s==k)return (char *)s;if(!*s)return 0;}}
char *strrchr(const char *s,int c){const char *r=0;unsigned char k=(unsigned char)c;do{if((unsigned char)*s==k)r=s;}while(*s++);return (char *)r;}
int strncmp(const char *a,const char *b,size_t n){while(n){unsigned char x=(unsigned char)*a++,y=(unsigned char)*b++;if(x!=y)return x-y;if(!x)return 0;n--;}return 0;}
