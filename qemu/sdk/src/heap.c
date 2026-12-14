#include "vibe/libc.h"
/* Single-threaded native process allocator. Each region is a real anonymous
 * mapping; adjacent free blocks coalesce and empty regions are unmapped. */
#define ALIGNMENT 16u
#define PAGE VM_ANON_PAGE_BYTES
#define MIN_REGION (4u*PAGE)
struct block {size_t size;struct block *next;unsigned free;unsigned reserved;uint64_t pad;};
struct region {struct region *next;size_t bytes;struct block *first;uint64_t pad;};
_Static_assert(sizeof(struct block)%ALIGNMENT==0&&sizeof(struct region)%ALIGNMENT==0,"heap alignment");
static struct region *regions;
static void *take(struct block *b,size_t n){if(b->size-n>=sizeof(*b)+ALIGNMENT){struct block *tail=(struct block*)((unsigned char*)(b+1)+n);*tail=(struct block){.size=b->size-n-sizeof(*tail),.next=b->next,.free=1};b->next=tail;b->size=n;}b->free=0;return b+1;}
void *vibe_malloc(size_t n){if(!n)n=1;if(n>SIZE_MAX-(ALIGNMENT-1)){vibe_errno=12;return 0;}n=(n+ALIGNMENT-1)&~(size_t)(ALIGNMENT-1);
 for(struct region *r=regions;r;r=r->next)for(struct block *b=r->first;b;b=b->next)if(b->free&&b->size>=n)return take(b,n);
 if(n>SIZE_MAX-sizeof(struct region)-sizeof(struct block)-(PAGE-1)){vibe_errno=12;return 0;}
 size_t bytes=(n+sizeof(struct region)+sizeof(struct block)+PAGE-1)&~(size_t)(PAGE-1);if(bytes<MIN_REGION)bytes=MIN_REGION;
 struct region *r=vibe_map_any(bytes);if(!r)return 0;
 /* Kernel copyout only accepts resident user pages. Populate the mapping. */
 volatile unsigned char *mem=(volatile unsigned char*)r;for(size_t off=0;off<bytes;off+=PAGE)mem[off]=0;
 struct block *b=(struct block*)(r+1);*r=(struct region){.next=regions,.bytes=bytes,.first=b};*b=(struct block){.size=bytes-sizeof(*r)-sizeof(*b),.free=1};regions=r;return take(b,n);
}
static struct block *lookup(void *p,struct region ***link){for(struct region **r=&regions;*r;r=&(*r)->next){for(struct block *b=(*r)->first;b;b=b->next)if((void*)(b+1)==p&&!b->free){if(link)*link=r;return b;}}return 0;}
static void merge(struct block *b){while(b->free&&b->next&&b->next->free){b->size+=sizeof(*b)+b->next->size;b->next=b->next->next;}}
void vibe_free(void *p){if(!p)return;struct region **link;struct block *b=lookup(p,&link);if(!b)return;b->free=1;struct region *r=*link;for(b=r->first;b;b=b->next)merge(b);if(r->first->free&&!r->first->next){struct region *next=r->next;size_t bytes=r->bytes;*link=next;if(vibe_unmap(r,bytes)){r->next=*link;*link=r;}}}
void *vibe_calloc(size_t n,size_t size){if(size&&n>SIZE_MAX/size){vibe_errno=12;return 0;}size_t bytes=n*size;void *p=vibe_malloc(bytes);if(p)memset(p,0,bytes);return p;}
void *vibe_realloc(void *p,size_t n){if(!p)return vibe_malloc(n);if(!n){vibe_free(p);return 0;}struct block *b=lookup(p,0);if(!b){vibe_errno=22;return 0;}if(n<=b->size)return p;void *q=vibe_malloc(n);if(q){memcpy(q,p,b->size);vibe_free(p);}return q;}
