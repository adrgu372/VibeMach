#include <assert.h>
#include <stdio.h>
#include "vibe/libc.h"
int main(void){char b[128];assert(memset(b,'x',sizeof(b))==b&&b[127]=='x');assert(memcpy(b,"abcdef",7)==b&&strlen(b)==6);assert(memmove(b+1,b,7)==b+1&&!strcmp(b,"aabcdef"));assert(memmove(b,b+1,7)==b&&!strcmp(b,"abcdef"));assert(strcmp("a","b")<0&&strcmp("b","a")>0&&memcmp("abc","abd",3)<0);puts("[SDK] PASS freestanding strings and overlapping memmove");return 0;}
