#include "vibe/libc.h"
static int exact(unsigned f,void *b,unsigned n,int writing){unsigned char *p=b;while(n){long r=writing?vibe_write(f,p,n):vibe_read(f,p,n);if(r<=0)return -1;p+=r;n-=(unsigned)r;}return 0;}
void _start(void){char cwd[64],b[73],ready[]="ready",err[]="stderr";struct vm_winsize size;if(!vibe_isatty(0)||vibe_tty_getsize(0,&size)||size.rows!=40||size.cols!=120||!vibe_getcwd(cwd,sizeof(cwd))||strcmp(cwd,"/disk/posixdir")||exact(1,ready,5,1)||exact(2,err,6,1))vibe_exit(2);
 for(unsigned k=0;k<20;k++){if(exact(0,b,sizeof(b),0)||exact(1,b,sizeof(b),1))vibe_exit(3);}vibe_exit(0);}
