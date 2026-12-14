#include "vibe/libc.h"
int main(int argc,char **argv,char **envp){
    (void)envp;
    vibe_printf("Hello from VibeSDK! Arguments: %d\n",argc);
    for(int i=0;i<argc;i++)vibe_printf("argv[%d] = %s\n",i,argv[i]);
    return 0;
}
