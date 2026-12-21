/* SPDX-License-Identifier: GPL-3.0-only
 * Bounded progressive YUV4MPEG2 4:2:0 parser. Fixed FRAME\n headers only. */
#ifndef VIBE_Y4M_H
#define VIBE_Y4M_H
#include <stdint.h>
struct y4m_info {unsigned w,h,num,den,bytes;uint64_t period;};
static int y4m_uint(const char **p,const char *end,unsigned *v){unsigned n=0;if(*p==end||**p<'0'||**p>'9')return -1;while(*p<end&&**p>='0'&&**p<='9'){if(n>100000u)return -1;n=n*10u+(unsigned)(*(*p)++-'0');}*v=n;return 0;}
static int y4m_header(const char *s,struct y4m_info *out){struct y4m_info i={0};unsigned seen=0;if(strlen(s)<10||memcmp(s,"YUV4MPEG2 ",10))return -1;const char *p=s+10;while(*p&&*p!='\n'){while(*p==' ')p++;if(!*p||*p=='\n')break;const char *e=p;while(*e&&*e!=' '&&*e!='\n')e++;char k=*p++;switch(k){case 'W':if(seen&1||y4m_uint(&p,e,&i.w)||p!=e)return -1;seen|=1;break;case 'H':if(seen&2||y4m_uint(&p,e,&i.h)||p!=e)return -1;seen|=2;break;case 'F':if(seen&4||y4m_uint(&p,e,&i.num)||p==e||*p++!=':'||y4m_uint(&p,e,&i.den)||p!=e)return -1;seen|=4;break;case 'I':if(e-p!=1||*p!='p')return -1;break;case 'C':if(seen&8)return -1;if(!((e-p==3&&!memcmp(p,"420",3))||(e-p==7&&!memcmp(p,"420jpeg",7))||(e-p==8&&!memcmp(p,"420mpeg2",8))||(e-p==8&&!memcmp(p,"420paldv",8))))return -1;seen|=8;break;case 'A':case 'X':break;default:return -1;}p=e;}if(*p!='\n'||p[1]||((seen&7)!=7)||i.w<2||i.h<2||i.w>320||i.h>240||((i.w|i.h)&1)||!i.num||!i.den||i.num>120000||i.den>120000||i.num>30u*i.den||i.den>i.num*2u)return -1;i.bytes=i.w*i.h*3/2;i.period=1000000000ull*i.den/i.num;*out=i;return 0;}
static unsigned y4m_clamp(int n){return (unsigned)(n<0?0:n>255?255:n);}
static uint32_t y4m_pixel(const unsigned char *f,const struct y4m_info *i,unsigned x,unsigned y){unsigned l=i->w*i->h,k=(y/2)*(i->w/2)+x/2;int c=(int)f[y*i->w+x]-16,d=(int)f[l+k]-128,e=(int)f[l+l/4+k]-128;int r=(298*c+409*e+128)>>8,g=(298*c-100*d-208*e+128)>>8,b=(298*c+516*d+128)>>8;return 0xff000000u|(y4m_clamp(r)<<16)|(y4m_clamp(g)<<8)|y4m_clamp(b);}
#endif
