/* SPDX-License-Identifier: GPL-3.0-only */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "y4m.h"
int main(int argc,char **argv){
 struct y4m_info i={0};
 assert(!y4m_header("YUV4MPEG2 W320 H240 F30000:1001 Ip A1:1 C420mpeg2\n",&i));
 assert(i.w==320&&i.h==240&&i.bytes==115200&&i.period==33366666);
 const char *bad[]={"", "YUV4MPEG2 W321 H240 F30:1 Ip C420jpeg\n", "YUV4MPEG2 W320 H241 F30:1 Ip C420jpeg\n", "YUV4MPEG2 W320 H240 F30:0 Ip C420jpeg\n", "YUV4MPEG2 W320 H240 F60:1 Ip C420jpeg\n", "YUV4MPEG2 W320 H240 F30:1 It C420jpeg\n", "YUV4MPEG2 W320 H240 F30:1 Ip C444\n", "YUV4MPEG2 W320 W64 H240 F30:1 Ip C420jpeg\n", "YUV4MPEG2 W99999999999 H240 F30:1 Ip C420jpeg\n", "YUV4MPEG2 W320 H240 F30:1 Ip C420jpeg", "YUV4MPEG2 W H2 F10:1 Ip C420jpeg\n"};
 for(unsigned k=0;k<sizeof(bad)/sizeof(*bad);k++)assert(y4m_header(bad[k],&i));
 assert(!y4m_header("YUV4MPEG2 W2 H2 F1:1 Ip C420jpeg\n",&i));
 unsigned char black[6]={16,16,16,16,128,128},white[6]={235,235,235,235,128,128};
 assert(y4m_pixel(black,&i,1,1)==0xff000000u&&y4m_pixel(white,&i,1,1)==0xffffffffu);
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);char header[256];assert(fgets(header,sizeof(header),f)&&!y4m_header(header,&i));
 unsigned char *buf=malloc(i.bytes);assert(buf);unsigned n=0;uint32_t prev=0;int changed=0;char mark[6];while(fread(mark,1,6,f)==6){assert(!memcmp(mark,"FRAME\n",6)&&fread(buf,1,i.bytes,f)==i.bytes);uint32_t c=y4m_pixel(buf,&i,i.w/2,i.h/2);if(n&&c!=prev)changed=1;prev=c;n++;}assert(feof(f)&&!ferror(f)&&n==24&&changed);free(buf);fclose(f);puts("[Y4M] PASS validated dimensions/rate/chroma, invalid headers, YUV colors and 24 actual sample frames");return 0;
}
