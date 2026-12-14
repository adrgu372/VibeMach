#include "../lib/vibe.h"
int main(kapi_t *k,int argc,char **argv) {
    (void)argc; (void)argv;
    unsigned char a[64], b[64];
    if(k->random_bytes(a,sizeof(a)) || k->random_bytes(b,sizeof(b))) { vibe_puts(k,"Hardware RNG unavailable.\n"); return 1; }
    unsigned diff=0, varied=0;
    for(unsigned i=0;i<64;i++){diff |= a[i]^b[i]; varied |= a[i]^a[0];}
    if(!diff || !varied){vibe_puts(k,"RNG sanity check FAILED.\n");return 1;}
    vibe_puts(k,"Hardware RNG basic sanity check OK (not a security validation).\n");return 0;
}
