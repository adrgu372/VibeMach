/* SPDX-License-Identifier: GPL-3.0-only */
/* TinyCC AOT frontend. The compiler runs with the musl port; compiled apps
 * use the bootstrap CRT by default or an experimental installed static musl SDK. */
#include "upstream/libtcc.c"
#ifndef VIBE_CC_INCLUDE
#define VIBE_CC_INCLUDE "/usr/include/vibecc"
#endif
#ifndef VIBE_CC_CRT
#define VIBE_CC_CRT "/usr/lib/vibecc-crt.o"
#endif
#ifndef VIBE_MUSL_SDK
#define VIBE_MUSL_SDK "/disk/apps/sdk/1.2.5"
#endif
#define SDK_FILE(p) VIBE_MUSL_SDK "/" p
static int usage(void){
    fputs("Usage: cc [--musl] [-c] [-Ipath] [-Dname=value] [-Uname] source.c [object.o ...] -o output\n"
          "Static AArch64; --musl uses the installed VPKG SDK (experimental).\n"
          "Output must not already exist.\n",stderr);return 2;
}
int main(int argc,char **argv){
    if(argc==2&&(!strcmp(argv[1],"--version")||!strcmp(argv[1],"-v"))){puts("TinyCC 0.9.28-vibemach (AArch64 VibeMach, AOT bootstrap)");return 0;}
    if(argc==2&&(!strcmp(argv[1],"-h")||!strcmp(argv[1],"--help"))){usage();return 0;}
    const char *out=NULL;int obj=0,files=0,musl=0;TCCState *s=tcc_new();if(!s)return 1;
    if(tcc_set_options(s,"-static -nostdlib -nostdinc")<0)goto bad;
    for(int i=1;i<argc;i++){
        char *a=argv[i];
        if(!strcmp(a,"-c"))obj=1;
        else if(!strcmp(a,"--musl"))musl=1;
        else if(!strcmp(a,"-o")){if(out||i+1>=argc||argv[i+1][0]=='-')goto bad;out=argv[++i];}
        else if(a[0]=='-'&&a[1]=='I'&&a[2]){if(tcc_add_include_path(s,a+2)<0)goto fail;}
        else if(a[0]=='-'&&a[1]=='D'&&a[2]){char *v=strchr(a+2,'=');if(v){*v=0;tcc_define_symbol(s,a+2,v+1);*v='=';}else tcc_define_symbol(s,a+2,"1");}
        else if(a[0]=='-'&&a[1]=='U'&&a[2])tcc_undefine_symbol(s,a+2);
        else if(a[0]=='-')goto bad;
        else files++;
    }
    if(!files||!out||(obj&&files!=1))goto bad;
    if(musl){
        if(tcc_add_sysinclude_path(s,SDK_FILE("include/tcc"))<0||tcc_add_sysinclude_path(s,SDK_FILE("include"))<0)goto fail;
    }else if(tcc_add_sysinclude_path(s,VIBE_CC_INCLUDE)<0)goto fail;
    if(tcc_set_output_type(s,obj?TCC_OUTPUT_OBJ:TCC_OUTPUT_EXE)<0)goto fail;
    if(musl&&!obj&&tcc_add_file(s,SDK_FILE("lib/entry.o"))<0)goto fail;
    for(int i=1;i<argc;i++){
        char *a=argv[i];if(!strcmp(a,"-o")){i++;continue;}if(a[0]=='-')continue;
        if(tcc_add_file(s,a)<0)goto fail;
    }
    if(!obj){
        if(musl){
            if(tcc_add_file(s,SDK_FILE("lib/start.o"))<0||tcc_add_file(s,SDK_FILE("lib/bridge.o"))<0||
               tcc_add_file(s,SDK_FILE("lib/libc.a"))<0||tcc_add_file(s,SDK_FILE("lib/libgcc.a"))<0||
               tcc_add_file(s,SDK_FILE("lib/libc.a"))<0||tcc_add_file(s,SDK_FILE("lib/libgcc.a"))<0)goto fail;
        }else if(tcc_add_file(s,VIBE_CC_CRT)<0)goto fail;
    }
    if(tcc_output_file(s,out)<0)goto fail;
    tcc_delete(s);printf("[CC] Wrote %s\n",out);return 0;
bad:tcc_delete(s);return usage();
fail:tcc_delete(s);return 1;
}
