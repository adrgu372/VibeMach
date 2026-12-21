#include <stdio.h>
/* Must be allocated outside the old 256 KiB executable limit. */
static volatile unsigned char table[768*1024];
static int square(int n){return n*n;}
int main(void){
    unsigned sum=0;for(unsigned i=0;i<sizeof table;i+=4096){if(table[i])return 11;table[i]=(unsigned char)(i/4096);sum+=table[i];}
    if(sum!=18336||square(7)!=49)return 12;
    puts("NATIVE CC GENERATED ELF PASS");return 0;
}
