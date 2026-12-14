#include "memory.h"
#include "string.h"
#include "fat32.h"
#include <stdint.h>
/* Bounded boot arena; firmware init is attempted once per boot. */
static unsigned char heap[2*1024*1024] __attribute__((aligned(64)));
static size_t used;
void *malloc(size_t n){if(n>sizeof(heap)-used)return 0;size_t a=(n+63u)&~(size_t)63;if(a>sizeof(heap)-used)return 0;void *p=heap+used;used+=a;return p;}
void free(void *p){(void)p;}
