#include "pi.h"
#include "glyphs.h"
extern uint32_t *pi_fb;
extern unsigned pi_w,pi_h,pi_pitch,pi_vh;
#define RH 20u
#define BG 0xff14263au
static unsigned row,col,top,shown,base_y,ring,scrolls,pan_fail;
static unsigned dirty_lo[2]={~0u,~0u},dirty_hi[2];
static uint32_t palette[16];
static void mark(unsigned y,unsigned h){unsigned p=ring&&y>=pi_h?1:0;if(y<dirty_lo[p])dirty_lo[p]=y;if(y+h>dirty_hi[p])dirty_hi[p]=y+h;}
static void clean_dirty(void){for(unsigned p=0;p<2;p++){if(dirty_lo[p]<dirty_hi[p])pi_screen_clean(pi_fb+(size_t)dirty_lo[p]*pi_pitch,(size_t)(dirty_hi[p]-dirty_lo[p])*pi_pitch*4);dirty_lo[p]=~0u;dirty_hi[p]=0;}}
static void fill(uint32_t *p,unsigned n,uint32_t v){while(n>=8){p[0]=v;p[1]=v;p[2]=v;p[3]=v;p[4]=v;p[5]=v;p[6]=v;p[7]=v;p+=8;n-=8;}while(n--)*p++=v;}
static unsigned logical_y(unsigned y){return ring?(top*RH+y)%pi_h:base_y+y;}
static void rowclear(unsigned r){unsigned y0=logical_y(r*RH);for(unsigned j=0;j<RH;j++){unsigned y=y0+j;fill(pi_fb+(size_t)y*pi_pitch,pi_w,BG);if(ring)fill(pi_fb+(size_t)(y+pi_h)*pi_pitch,pi_w,BG);}mark(y0,RH);if(ring)mark(y0+pi_h,RH);}
/* Copy whole pixel words, including when source and destination overlap. */
static void copy_words(uint32_t *d,const uint32_t *s,size_t n){if(d==s)return;if(d<s){for(size_t i=0;i<n;i++)d[i]=s[i];}else while(n){--n;d[n]=s[n];}}
void pi_screen_start(void){
    row=col=top=shown=base_y=scrolls=pan_fail=0;
    dirty_lo[0]=dirty_lo[1]=~0u;dirty_hi[0]=dirty_hi[1]=0;
    ring=pi_fb&&pi_h%RH==0&&pi_vh>=2*pi_h;
    for(unsigned v=0;v<16;v++){unsigned r=(20*(15-v)+225*v)/15,g=(38*(15-v)+240*v)/15,b=(58*(15-v)+249*v)/15;palette[v]=0xff000000u|(r<<16)|(g<<8)|b;}
}
const char *pi_screen_mode(void){return ring?"hardware pan":"fast page wrap";}
unsigned pi_screen_scrolls(void){return scrolls;}
unsigned pi_screen_pan_failures(void){return pan_fail;}
void pi_screen_flush(void){
    if(!pi_fb)return;
    clean_dirty();
    if(ring&&shown!=top){
        if(!pi_screen_set_offset(top*RH)){shown=top;return;}
        /* Recover the viewport and preserve the entire text image if panning fails. */
        unsigned y=shown*RH,actual;
        if(!pi_screen_get_offset(&actual)&&actual<=pi_vh-pi_h)y=actual;
        copy_words(pi_fb+(size_t)y*pi_pitch,pi_fb+(size_t)top*RH*pi_pitch,(size_t)pi_h*pi_pitch);
        base_y=y;ring=0;pan_fail++;
        pi_screen_clean(pi_fb+(size_t)y*pi_pitch,(size_t)pi_h*pi_pitch*4);
    }
}
static void nextrow(void){
    col=0;row++;
    if(row>=pi_h/RH){unsigned rows=pi_h/RH;scrolls++;row=rows-1;
        if(ring)top=(top+1)%rows;
        else{
            /* On firmware without panning, clear once per page instead of
             * reading/copying an uncached framebuffer on every newline. */
            row=0;
            for(unsigned y=0;y<pi_h;y++)fill(pi_fb+(size_t)(base_y+y)*pi_pitch,pi_w,BG);
            mark(base_y,pi_h);
        }
    }
    rowclear(row);
}
void pi_screen_char(char c){
    if(!pi_fb)return;
    if(c=='\r'){col=0;return;}if(c=='\n'){nextrow();return;}if(c=='\b'){if(col)col--;return;}
    if(c<32||c>126)c='?';
    unsigned ch=(unsigned)c-32;
    if(col*8+16>pi_w)nextrow();
    unsigned x0=col*8+8,y0=logical_y(row*RH+1);
    for(unsigned j=0;j<MONO_GH;j++){
        uint32_t *dst=pi_fb+(size_t)(y0+j)*pi_pitch+x0;
        uint32_t *mirror=ring?dst+(size_t)pi_h*pi_pitch:dst;
        for(unsigned x=0;x<8;x++){unsigned i=j*MONO_GW+x,v=mono_glyph[ch][i/2];uint32_t p=palette[(i&1)?v&15:v>>4];dst[x]=p;if(ring)mirror[x]=p;}
    }
    mark(y0,MONO_GH);if(ring)mark(y0+pi_h,MONO_GH);col++;
}
void pi_screen_triangle(const uint32_t *p,unsigned n){
    if(!pi_fb||n>pi_w||n>pi_h||n>256)return;
    unsigned x0=pi_w-n;
    for(unsigned j=0;j<n;j++){unsigned y=logical_y(j);uint32_t *d=pi_fb+(size_t)y*pi_pitch+x0;for(unsigned x=0;x<n;x++){d[x]=p[j*n+x];if(ring)d[(size_t)pi_h*pi_pitch+x]=p[j*n+x];}mark(y,1);if(ring)mark(y+pi_h,1);}
    pi_screen_flush();
}
