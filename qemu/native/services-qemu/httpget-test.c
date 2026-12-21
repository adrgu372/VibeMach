/* SPDX-License-Identifier: GPL-3.0-only */
#define main native_httpget_main
#include "apps/httpget.c"
#undef main
#include <assert.h>
#include <stdio.h>
#include <string.h>
int vibe_errno;
static char out[8192],request[256];static unsigned out_len,req_len,read_at,closed,connect_attempts,write_attempts,scenario;
static const char response[]="HTTP/1.0 200 OK\r\n\r\nvm> \n\033hello\n";
int vibe_printf(const char *fmt,...){va_list a;va_start(a,fmt);int n=vsnprintf(out+out_len,sizeof(out)-out_len,fmt,a);va_end(a);assert(n>=0&&(unsigned)n<sizeof(out)-out_len);out_len+=(unsigned)n;return n;}
int vibe_snprintf(char *b,size_t n,const char *f,...){va_list a;va_start(a,f);int rc=vsnprintf(b,n,f,a);va_end(a);return rc;}
long vibe_write(unsigned fd,const void *p,size_t n){assert(fd==1&&n<sizeof(out)-out_len);if(n>11)n=11;memcpy(out+out_len,p,n);out_len+=(unsigned)n;out[out_len]=0;return (long)n;}
int vibe_nanosleep(uint64_t ns){assert(ns==20000000);return 0;}
long vibe_tcp_connect(uint32_t ip,unsigned port){assert(ip==VM_IPV4(10,0,2,2)&&port==40808);if(!connect_attempts++){vibe_errno=11;return -1;}return 77;}
int vibe_tcp_status(long h){assert(h==77);if(scenario==1){vibe_errno=111;return -1;}return 1;}
long vibe_tcp_write(long h,const void *p,size_t n){assert(h==77);if(!write_attempts++){vibe_errno=11;return -1;}if(n>9)n=9;assert(n<sizeof(request)-req_len);memcpy(request+req_len,p,n);req_len+=(unsigned)n;request[req_len]=0;return (long)n;}
long vibe_tcp_read(long h,void *p,size_t n){assert(h==77);if(read_at>=sizeof(response)-1)return 0;if(n>7)n=7;if(n>sizeof(response)-1-read_at)n=sizeof(response)-1-read_at;memcpy(p,response+read_at,n);read_at+=(unsigned)n;return (long)n;}
int vibe_tcp_close(long h){assert(h==77);closed++;return 0;}
int main(void){uint32_t ip;assert(!address("10.0.2.2",&ip)&&ip==VM_IPV4(10,0,2,2));assert(address("256.1.1.1",&ip)&&address("1.2.3",&ip)&&address("1.2.3.4.5",&ip));assert(safe_path("/abc?q=x")&&!safe_path("/x\r\n")&&!safe_path("/a b")&&!safe_path("/x#y"));char *argv[]={"httpget","10.0.2.2","40808","/",0};assert(!native_httpget_main(4,argv,0)&&closed==1&&strstr(request,"GET / HTTP/1.0\r\nHost: 10.0.2.2:40808\r\n")&&strstr(out,"| HTTP/1.0 200 OK\n| \n| vm> \n| .hello")&&!strchr(out,27)&&!strstr(out,"\nvm> "));scenario=1;assert(native_httpget_main(4,argv,0)==1&&closed==2&&strstr(out,"handshake (111)"));puts("[HTTPGET] PASS input validation, retry, partial send/receive, sanitized console, EOF and refusal");return 0;}
