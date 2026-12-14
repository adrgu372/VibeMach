/* Exercise the exact console renderer on the host. Firmware offsets are mocked. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "pi.h"
#include "glyphs.h"
#define W 640u
#define H 400u
#define P 648u
#define RH 20u
#define BG 0xff14263au
static uint32_t mem[2*H*P+2],expected[H*P];
uint32_t *pi_fb=mem+1;
unsigned pi_w=W,pi_h=H,pi_pitch=P,pi_vh;
static unsigned actual_y,set_count,fail_at,rrow,rcol,rscroll;
static int fail_after_apply;
void pi_screen_clean(const void *p,size_t n){assert((const uint32_t*)p>=pi_fb);assert((const uint8_t*)p+n<=(const uint8_t*)(pi_fb+pi_vh*P));}
int pi_screen_set_offset(unsigned y){assert(y<=pi_vh-H);++set_count;if(set_count==fail_at){if(fail_after_apply)actual_y=y;return -1;}actual_y=y;return 0;}
int pi_screen_get_offset(unsigned *y){*y=actual_y;return 0;}
static void ref_rowclear(unsigned r){for(unsigned y=r*RH;y<(r+1)*RH;y++)for(unsigned x=0;x<W;x++)expected[y*P+x]=BG;}
static void ref_next(int page){rcol=0;rrow++;if(rrow>=H/RH){rscroll++;if(page){rrow=0;for(unsigned y=0;y<H/RH;y++)ref_rowclear(y);}else{memmove(expected,expected+RH*P,(H-RH)*P*4);rrow=H/RH-1;}}ref_rowclear(rrow);}
static void ref_char(char c,int page){if(c=='\r'){rcol=0;return;}if(c=='\n'){ref_next(page);return;}if(c=='\b'){if(rcol)rcol--;return;}if(c<32||c>126)c='?';if(rcol*8+16>W)ref_next(page);unsigned ch=c-32;for(unsigned j=0;j<MONO_GH;j++)for(unsigned x=0;x<8;x++){unsigned i=j*MONO_GW+x,v=mono_glyph[ch][i/2];v=(i&1)?v&15:v>>4;unsigned r=(20*(15-v)+225*v)/15,g=(38*(15-v)+240*v)/15,b=(58*(15-v)+249*v)/15;expected[(rrow*RH+1+j)*P+rcol*8+8+x]=0xff000000u|(r<<16)|(g<<8)|b;}rcol++;}
static void compare(void){assert(mem[0]==0xdeadbeef&&mem[2*H*P+1]==0xdeadbeef);assert(!memcmp(pi_fb+actual_y*P,expected,sizeof(expected)));assert(pi_screen_scrolls()==rscroll);}
static void feed(const char *s,int page){for(;*s;s++){ref_char(*s,page);pi_screen_char(*s);}}
static void reset(unsigned virtual_height,unsigned failure,int applied){actual_y=set_count=rrow=rcol=rscroll=0;fail_at=failure;fail_after_apply=applied;pi_vh=virtual_height;for(unsigned i=0;i<2*H*P;i++)pi_fb[i]=BG;for(unsigned i=0;i<H*P;i++)expected[i]=BG;mem[0]=mem[2*H*P+1]=0xdeadbeef;pi_screen_start();}
static void triangle(void){uint32_t tile[64*64];for(unsigned i=0;i<64*64;i++)tile[i]=0xff000000u|i;for(unsigned y=0;y<64;y++)memcpy(expected+y*P+W-64,tile+y*64,64*4);pi_screen_triangle(tile,64);compare();}
static void run(unsigned vh,unsigned failure,int applied){reset(vh,failure,applied);for(unsigned line=0;line<180;line++){char s[128];snprintf(s,sizeof(s),"Line %03u: ABC abc 0123456789 [] \\ |",line);int page=!strcmp(pi_screen_mode(),"fast page wrap");feed(s,page);feed("\b!\rZ\n",page);pi_screen_flush();compare();if(line==27||line==78)triangle();}if(vh==2*H&&!failure){assert(set_count>H/RH*4);assert(!pi_screen_pan_failures());assert(!strcmp(pi_screen_mode(),"hardware pan"));assert(!memcmp(pi_fb,pi_fb+H*P,H*P*4));}if(failure)assert(pi_screen_pan_failures()==1);if(vh==H)assert(set_count==0);printf("PASS: virtual=%u fail=%u applied=%d scrolls=%u\n",vh,failure,applied,rscroll);}
int main(void){run(2*H,0,0);run(H,0,0);run(2*H,5,0);run(2*H,5,1);reset(2*H,0,0);for(unsigned i=0;i<2000;i++){ref_char('X',0);pi_screen_char('X');}pi_screen_flush();compare();puts("PASS: multi-scroll flush and auto-wrap");return 0;}
