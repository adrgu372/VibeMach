/* SPDX-License-Identifier: GPL-3.0-only */
#define _POSIX_C_SOURCE 200809L
#define VIBEUTILS_HOST_TEST 1
#define main native_utils_main
#include "apps/vibeutils.c"
#undef main
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <fcntl.h>
#include <string.h>
int vibe_errno;
static struct {FILE *file;DIR *dir;} fds[12];
static char output_buffer[8192];static unsigned output_len;
int vibe_printf(const char *fmt,...){va_list a;va_start(a,fmt);int n=vsnprintf(output_buffer+output_len,sizeof(output_buffer)-output_len,fmt,a);va_end(a);assert(n>=0&&(unsigned)n<sizeof(output_buffer)-output_len);output_len+=(unsigned)n;return n;}
static void output_reset(void){output_len=0;output_buffer[0]=0;}
static int file_stat(const char *p,struct vm_stat *v,int follow){struct stat s;int rc=follow?stat(p,&s):lstat(p,&s);if(rc){vibe_errno=errno;return -1;}*v=(struct vm_stat){.mode=(uint32_t)s.st_mode,.size=(uint64_t)s.st_size};return 0;}
int vibe_stat(const char *p,struct vm_stat *v){return file_stat(p,v,1);}int vibe_lstat(const char *p,struct vm_stat *v){return file_stat(p,v,0);}
long vibe_open(const char *p,unsigned flags){assert(flags==VM_O_READ);struct stat s;if(stat(p,&s)){vibe_errno=errno;return -1;}unsigned i;for(i=0;i<12;i++)if(!fds[i].file&&!fds[i].dir)break;if(i==12){vibe_errno=24;return -1;}if(S_ISDIR(s.st_mode))fds[i].dir=opendir(p);else fds[i].file=fopen(p,"rb");if(!fds[i].file&&!fds[i].dir){vibe_errno=errno;return -1;}return i;}
long vibe_close(unsigned fd){assert(fd<12);int r=fds[fd].dir?closedir(fds[fd].dir):fclose(fds[fd].file);fds[fd].dir=0;fds[fd].file=0;return r;}
long vibe_read(unsigned fd,void *b,size_t n){assert(fd<12&&fds[fd].file);if(n>17)n=17;size_t z=fread(b,1,n,fds[fd].file);if(!z&&ferror(fds[fd].file)){vibe_errno=5;return -1;}return (long)z;}
long vibe_readdir(unsigned fd,char *name,size_t n){assert(fd<12&&fds[fd].dir);errno=0;struct dirent *d=readdir(fds[fd].dir);if(!d){if(errno){vibe_errno=errno;return -1;}return 0;}size_t len=strlen(d->d_name);assert(len<n);memcpy(name,d->d_name,len+1);return (long)len;}
static void write_file(const char *p,const char *s){FILE *f=fopen(p,"wb");assert(f&&fwrite(s,1,strlen(s),f)==strlen(s)&&!fclose(f));}
int main(void){char old[1024];assert(getcwd(old,sizeof(old)));char tmp[]="/tmp/vmu-XXXXXX";assert(mkdtemp(tmp)&&!chdir(tmp));write_file("abc.txt","abc");write_file("same.txt","abc");write_file("different.txt","abd");write_file("short.txt","ab");write_file("empty.txt","");assert(!mkdir("sub",0700));write_file("sub/inside.txt","text");assert(!symlink(".","loop"));assert(u_match("foo.txt","*.txt")&&u_match("ab","a?")&&u_match("a*b","a*b")&&!u_match("foo.txt","*.bin")&&u_match("","*"));assert(!u_hash("abc.txt")&&strstr(output_buffer,"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));output_reset();assert(!u_hash("empty.txt")&&strstr(output_buffer,"e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));output_reset();assert(!u_cmp("abc.txt","same.txt",0)&&!output_len);assert(u_cmp("abc.txt","different.txt",0)==1&&strstr(output_buffer,"byte 3"));output_reset();assert(u_cmp("abc.txt","short.txt",0)==1&&strstr(output_buffer,"EOF"));output_reset();assert(u_cmp("abc.txt","short.txt",1)==1&&!output_len);assert(u_cmp("missing","abc.txt",0)==2);output_reset();visits=0;assert(!u_find(".","*.txt",0)&&strstr(output_buffer,"./abc.txt\n")&&strstr(output_buffer,"./sub/inside.txt\n")&&!strstr(output_buffer,"loop/"));for(unsigned i=0;i<12;i++)assert(!fds[i].file&&!fds[i].dir);assert(!unlink("abc.txt")&&!unlink("same.txt")&&!unlink("different.txt")&&!unlink("short.txt")&&!unlink("empty.txt")&&!unlink("loop")&&!unlink("sub/inside.txt")&&!rmdir("sub")&&!chdir(old)&&!rmdir(tmp));puts("[COREUTILS] PASS SHA256 known vectors, short-read compare, recursive find, wildcard and symlink refusal");return 0;}
