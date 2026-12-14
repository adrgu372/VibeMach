#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "vibe/libc.h"
int vibe_errno;
static _Alignas(4096) unsigned char memory[VM_ANON_PAGES*VM_ANON_PAGE_BYTES];static unsigned char used[VM_ANON_PAGES];
void *vibe_map_any(size_t n){unsigned pages=n/4096,run=0;if(n%4096||!pages||pages>VM_ANON_PAGES){vibe_errno=12;return 0;}for(unsigned j=0;j<VM_ANON_PAGES;j++){run=used[j]?0:run+1;if(run==pages){unsigned k=j+1-pages;for(unsigned i=k;i<=j;i++)used[i]=1;memset(memory+k*4096,0,n);return memory+k*4096;}}vibe_errno=12;return 0;}
int vibe_unmap(void *p,size_t n){unsigned k=((unsigned char*)p-memory)/4096;assert(k+n/4096<=VM_ANON_PAGES);for(unsigned i=k;i<k+n/4096;i++){assert(used[i]);used[i]=0;}return 0;}
long vibe_write(unsigned f,const void *p,size_t n){(void)f;(void)p;return (long)n;}
int main(void){
 char *a=vibe_malloc(37),*b=vibe_calloc(11,7);assert(a&&b&&((uintptr_t)a%16)==0);for(unsigned i=0;i<77;i++)assert(!b[i]);memset(a,0x39,37);a=vibe_realloc(a,20000);assert(a);for(unsigned i=0;i<37;i++)assert(a[i]==0x39);vibe_free(a);vibe_free(b);for(unsigned i=0;i<VM_ANON_PAGES;i++)assert(!used[i]);assert(!vibe_calloc(SIZE_MAX,2));
 void *slots[128]={0};for(unsigned k=0;k<20000;k++){unsigned i=(k*137u)%128;if(slots[i]){vibe_free(slots[i]);slots[i]=0;}else{slots[i]=vibe_malloc(8+(k%251));assert(slots[i]);memset(slots[i],(int)k,8+(k%251));}}for(unsigned i=0;i<128;i++)vibe_free(slots[i]);for(unsigned i=0;i<VM_ANON_PAGES;i++)assert(!used[i]);
 char out[128],want[128];int n=vibe_snprintf(out,sizeof(out),"%s %05d %llx %zu %c %% %lld","test",-42,0x123456789ULL,(size_t)42,'!',(long long)INT64_MIN);int m=snprintf(want,sizeof(want),"%s %05d %llx %zu %c %% %lld","test",-42,0x123456789ULL,(size_t)42,'!',(long long)INT64_MIN);assert(n==m&&!strcmp(out,want));assert(vibe_snprintf(out,4,"hello")==5&&!strcmp(out,"hel"));assert(vibe_snprintf(0,0,"%u",123u)==3);assert(vibe_snprintf(out,sizeof(out),"%q")<0);
 char *e[]={"PATH=/bin","TERM=vt100","EMPTY=",0};vibe_environ=e;assert(!strcmp(vibe_getenv("PATH"),"/bin")&&!strcmp(vibe_getenv("EMPTY"),"")&&!vibe_getenv("PAT")&&!vibe_getenv("PATH="));puts("[LIBC] PASS heap reuse/coalescing, calloc/realloc, 20000 allocation cycles, formatting and environment");return 0;
}
