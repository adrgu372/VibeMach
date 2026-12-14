#include "vibe/libc.h"
char **vibe_environ;
char *vibe_getenv(const char *name){if(!name||!*name||!vibe_environ)return 0;size_t n=0;while(name[n]&&name[n]!='=')n++;if(name[n])return 0;for(char **p=vibe_environ;*p;p++){size_t i=0;while(i<n&&(*p)[i]&&(*p)[i]==name[i])i++;if(i==n&&(*p)[i]=='=')return *p+i+1;}return 0;}
