#include "vibe/libc.h"
#include "vibe/ui.h"
#define SURFACE_ADDR (VM_ANON_BASE+32u*VM_ANON_PAGE_BYTES)
int main(int argc,char **argv,char **envp){(void)envp;if(argc!=2||strcmp(argv[1],"paint"))return 1;struct vui_surface s={(uint32_t*)(uintptr_t)SURFACE_ADDR,128,64,128};vui_fill(&s,(struct vui_rect){0,0,128,64},0xffeef3f8);vui_fill(&s,(struct vui_rect){0,0,128,12},0xff284f7a);for(int i=0;i<3;i++)vui_fill(&s,(struct vui_rect){8,20+i*10,100-i*15,4},0xffa4b9cd);vui_fill(&s,(struct vui_rect){112,3,7,6},0xfff0a070);return 0;}
