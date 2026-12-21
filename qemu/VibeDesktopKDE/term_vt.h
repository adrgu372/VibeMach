#ifndef VIBE_TERM_VT_H
#define VIBE_TERM_VT_H
/* Compact VT100/ANSI terminal state machine for VibeDesktop's VibeTerm.
 * Screen/scrollback storage is heap-backed; parser is incremental. */
#include "vibe/libc.h"

#define VT_MAX_COLS 240u
#define VT_SCROLL_LINES 512u
#define VT_DEF_FG 0xffe4e9efu
#define VT_DEF_BG 0xff17293bu

struct vt_cell { uint32_t ch, fg, bg; uint8_t attr, pad[3]; };
struct vt_line { struct vt_cell *cells; unsigned width; };
enum { VT_BOLD=1u, VT_REVERSE=2u, VT_UNDERLINE=4u, VT_DIM=8u };

struct vt_state {
    struct vt_cell *screen, *main_screen, *alt_screen;
    int cols, rows, alt_active;
    int main_cx, main_cy, main_top, main_bottom;
    struct vt_line scroll[VT_SCROLL_LINES];
    unsigned scroll_head, scroll_count;
    int view_offset;
    int cx, cy, top, bottom;
    int saved_x, saved_y; uint32_t saved_fg, saved_bg; unsigned saved_attr;
    uint32_t fg, bg; unsigned attr;
    int wrap, origin, insert, cursor_visible, app_cursor;
    int parser, private, param_count;
    unsigned params[16];
    unsigned char utf[4]; unsigned utf_len, utf_need;
    uint32_t utf_cp;
    char reply[64]; unsigned reply_len;
};

static uint32_t vt_palette[16] = {
    0xff000000u,0xffcd3131u,0xff0dbc79u,0xffe5e510u,0xff2472c8u,0xffbc3fbc,0xff11a8cd,0xffe5e5e5u,
    0xff666666u,0xfff14c4cu,0xff23d18bu,0xfff9f1a5u,0xff3b8eeau,0xffd670d6u,0xff29b8dbu,0xffffffffu
};
static void vt_line_reset(struct vt_cell *c, int cols, uint32_t bg) {
    for (int i=0;i<cols;i++) { c[i].ch=' '; c[i].fg=VT_DEF_FG; c[i].bg=bg; c[i].attr=0; }
}
static void vt_alloc_screen(struct vt_state *v, struct vt_cell **out, int rows, int cols) {
    (void)v;
    *out=(struct vt_cell*)vibe_malloc((size_t)rows*(size_t)cols*sizeof(struct vt_cell));
    if(*out) vt_line_reset(*out, rows*cols, VT_DEF_BG);
}
static void vt_init(struct vt_state *v, int cols, int rows) {
    memset(v,0,sizeof(*v));
    if(cols<2)cols=2;
    if(cols>(int)VT_MAX_COLS)cols=(int)VT_MAX_COLS;
    if(rows<2)rows=2;
    v->cols=cols; v->rows=rows; v->fg=VT_DEF_FG; v->bg=VT_DEF_BG;
    v->wrap=1; v->cursor_visible=1; v->bottom=rows-1;
    vt_alloc_screen(v,&v->main_screen,rows,cols);
    v->screen=v->main_screen;
}
static void vt_free_alt(struct vt_state *v) {
    if(v->alt_screen) { vibe_free(v->alt_screen); v->alt_screen=0; }
}
static void vt_clear_screen(struct vt_state *v) {
    if(v->screen) vt_line_reset(v->screen,v->rows*v->cols,v->bg);
    v->cx=v->cy=0; v->top=0; v->bottom=v->rows-1;
}
static void vt_clear_scroll(struct vt_state *v) {
    for(unsigned i=0;i<v->scroll_count;i++) {
        struct vt_line *l=&v->scroll[(v->scroll_head+VT_SCROLL_LINES-v->scroll_count+i)%VT_SCROLL_LINES];
        if(l->cells){ vibe_free(l->cells); l->cells=0; l->width=0; }
    }
    v->scroll_head=v->scroll_count=0; v->view_offset=0;
}
static void vt_resize(struct vt_state *v,int cols,int rows) {
    if(cols<2)cols=2;
    if(cols>(int)VT_MAX_COLS)cols=(int)VT_MAX_COLS;
    if(rows<2)rows=2;
    if(cols==v->cols&&rows==v->rows)return;
    struct vt_cell *ns=(struct vt_cell*)vibe_malloc((size_t)cols*(size_t)rows*sizeof(struct vt_cell));
    if(!ns)return;
    vt_line_reset(ns,cols*rows,VT_DEF_BG);
    if(v->screen){
        int mc=cols<v->cols?cols:v->cols, mr=rows<v->rows?rows:v->rows;
        for(int r=0;r<mr;r++)memcpy(&ns[r*cols],&v->screen[r*v->cols],(size_t)mc*sizeof(struct vt_cell));
        if(v->screen==v->main_screen){ vibe_free(v->main_screen); v->main_screen=ns; }
        else { vibe_free(v->alt_screen); v->alt_screen=ns; }
    } else v->main_screen=ns;
    v->screen=ns; v->cols=cols; v->rows=rows;
    if(v->cx>=cols)v->cx=cols-1;
    if(v->cy>=rows)v->cy=rows-1;
    if(v->top>=rows)v->top=0;
    if(v->bottom>=rows||v->bottom<v->top)v->bottom=rows-1;
    if(v->saved_x>=cols)v->saved_x=cols-1;
    if(v->saved_y>=rows)v->saved_y=rows-1;
}
static void vt_push_scroll(struct vt_state *v, const struct vt_cell *line) {
    if(v->alt_active||!line)return;
    struct vt_line *l=&v->scroll[v->scroll_head];
    if(l->width< (unsigned)v->cols || !l->cells) {
        struct vt_cell *nc=(struct vt_cell*)vibe_realloc(l->cells,(size_t)v->cols*sizeof(struct vt_cell));
        if(!nc)return;
        l->cells=nc; l->width=(unsigned)v->cols;
    }
    memcpy(l->cells,line,(size_t)v->cols*sizeof(struct vt_cell)); l->width=(unsigned)v->cols;
    v->scroll_head=(v->scroll_head+1)%VT_SCROLL_LINES;
    if(v->scroll_count<VT_SCROLL_LINES)v->scroll_count++;
    if(v->view_offset>0&&v->view_offset<(int)v->scroll_count)v->view_offset++;
}
static struct vt_cell *vt_screen_line(struct vt_state *v,int row){return &v->screen[row*v->cols];}
static void vt_scroll_region_up(struct vt_state *v,int top,int bottom,int n) {
    if(top<0)top=0;
    if(bottom>=v->rows)bottom=v->rows-1;
    if(top>bottom||n<=0)return;
    if(n>bottom-top+1)n=bottom-top+1;
    if(top==0) { for(int k=0;k<n;k++) vt_push_scroll(v,vt_screen_line(v,k)); }
    for(int r=top;r<=bottom-n;r++)memcpy(vt_screen_line(v,r),vt_screen_line(v,r+n),(size_t)v->cols*sizeof(struct vt_cell));
    for(int r=bottom-n+1;r<=bottom;r++)vt_line_reset(vt_screen_line(v,r),v->cols,v->bg);
}
static void vt_scroll_region_down(struct vt_state *v,int top,int bottom,int n) {
    if(top<0)top=0;
    if(bottom>=v->rows)bottom=v->rows-1;
    if(top>bottom||n<=0)return;
    if(n>bottom-top+1)n=bottom-top+1;
    for(int r=bottom;r>=top+n;r--)memcpy(vt_screen_line(v,r),vt_screen_line(v,r-n),(size_t)v->cols*sizeof(struct vt_cell));
    for(int r=top;r<top+n;r++)vt_line_reset(vt_screen_line(v,r),v->cols,v->bg);
}
static void vt_linefeed(struct vt_state *v) {
    if(v->cy==v->bottom)vt_scroll_region_up(v,v->top,v->bottom,1); else if(v->cy<v->rows-1)v->cy++;
}
static void vt_reverse_index(struct vt_state *v) {
    if(v->cy==v->top)vt_scroll_region_down(v,v->top,v->bottom,1); else if(v->cy>0)v->cy--;
}
static void vt_newline(struct vt_state *v){v->cx=0;vt_linefeed(v);}
static void vt_put(struct vt_state *v,uint32_t ch) {
    if(ch=='\t') { int next=(v->cx+8)&~7; if(next>=v->cols)next=v->cols-1; for(;v->cx<next;v->cx++){struct vt_cell *c=&v->screen[v->cy*v->cols+v->cx];c->ch=' ';c->fg=v->fg;c->bg=v->bg;c->attr=0;} return; }
    if(v->cx>=v->cols) { if(v->wrap) { v->cx=0; vt_linefeed(v); } else v->cx=v->cols-1; }
    struct vt_cell *c=&v->screen[v->cy*v->cols+v->cx];
    if(v->insert) {
        for(int x=v->cols-1;x>v->cx;x--)v->screen[v->cy*v->cols+x]=v->screen[v->cy*v->cols+x-1];
        c=&v->screen[v->cy*v->cols+v->cx];
    }
    c->ch=ch; c->fg=v->fg; c->bg=v->bg; c->attr=(uint8_t)v->attr;
    if(v->cx<v->cols-1)v->cx++; else if(!v->wrap)v->cx=v->cols-1; else v->cx=v->cols;
}
static void vt_alt_enter(struct vt_state *v,int save_cursor) {
    if(v->alt_active)return;
    if(save_cursor){v->saved_x=v->cx;v->saved_y=v->cy;v->saved_fg=v->fg;v->saved_bg=v->bg;v->saved_attr=v->attr;}
    v->main_cx=v->cx;v->main_cy=v->cy;v->main_top=v->top;v->main_bottom=v->bottom;
    if(!v->alt_screen)vt_alloc_screen(v,&v->alt_screen,v->rows,v->cols);
    if(!v->alt_screen)return;
    v->screen=v->alt_screen; v->alt_active=1;
    vt_line_reset(v->screen,v->rows*v->cols,v->bg);
    v->cx=v->cy=0;v->top=0;v->bottom=v->rows-1;v->view_offset=0;
}
static void vt_alt_leave(struct vt_state *v,int restore_cursor) {
    if(!v->alt_active)return;
    v->screen=v->main_screen; v->alt_active=0;
    v->cx=v->main_cx; v->cy=v->main_cy; v->top=v->main_top; v->bottom=v->main_bottom;
    if(restore_cursor){v->cx=v->saved_x;v->cy=v->saved_y;v->fg=v->saved_fg;v->bg=v->saved_bg;v->attr=v->saved_attr;}
    if(v->cx>=v->cols)v->cx=v->cols-1;
    if(v->cy>=v->rows)v->cy=v->rows-1;
    if(v->bottom>=v->rows||v->bottom<v->top){v->top=0;v->bottom=v->rows-1;}
}
static void vt_reply(struct vt_state *v,const char *s,unsigned n) {
    if(n>sizeof(v->reply)-v->reply_len)n=(unsigned)sizeof(v->reply)-v->reply_len;
    memcpy(v->reply+v->reply_len,s,n);v->reply_len+=n;
}
static void vt_reply_num(struct vt_state *v,unsigned value,int final,char prefix) {
    char b[24];unsigned n=0;char t[12];unsigned k=0;
    b[n++]=27;b[n++]='[';if(prefix)b[n++]=prefix;
    if(!value){t[k++]='0';}else{while(value){t[k++]=(char)('0'+value%10);value/=10;}}
    while(k)b[n++]=t[--k];
    b[n++]=(char)final;vt_reply(v,b,n);
}
static void vt_sgr(struct vt_state *v) {
    if(v->param_count==0){v->fg=VT_DEF_FG;v->bg=VT_DEF_BG;v->attr=0;return;}
    for(int i=0;i<v->param_count;i++) {
        unsigned p=v->params[i];
        if(p==0){v->fg=VT_DEF_FG;v->bg=VT_DEF_BG;v->attr=0;}
        else if(p==1)v->attr|=VT_BOLD; else if(p==2)v->attr|=VT_DIM;
        else if(p==4)v->attr|=VT_UNDERLINE; else if(p==7)v->attr|=VT_REVERSE;
        else if(p==22)v->attr&=~VT_BOLD; else if(p==24)v->attr&=~VT_UNDERLINE; else if(p==27)v->attr&=~VT_REVERSE;
        else if(p>=30&&p<=37)v->fg=vt_palette[p-30];
        else if(p==39)v->fg=VT_DEF_FG;
        else if(p>=40&&p<=47)v->bg=vt_palette[p-40];
        else if(p==49)v->bg=VT_DEF_BG;
        else if(p>=90&&p<=97)v->fg=vt_palette[p-90+8];
        else if(p>=100&&p<=107)v->bg=vt_palette[p-100+8];
        else if(p==38||p==48) {
            uint32_t col=0;
            if(i+1<v->param_count&&v->params[i+1]==5&&i+2<v->param_count){unsigned idx=v->params[i+2];col=idx<16?vt_palette[idx]:((idx>=232)?(0xff000000u|((uint32_t)((idx-232)*10)<<16)|((uint32_t)((idx-232)*10)<<8)|(uint32_t)((idx-232)*10)):0xff808080u);i+=2;}
            else if(i+1<v->param_count&&v->params[i+1]==2&&i+4<v->param_count){col=0xff000000u|((v->params[i+2]&255)<<16)|((v->params[i+3]&255)<<8)|(v->params[i+4]&255);i+=4;}
            if(p==38)v->fg=col; else v->bg=col;
        } else if(p==3) {} /* italic unsupported */
    }
}
static void vt_csi(struct vt_state *v,unsigned char final) {
    unsigned p0=(v->param_count>0&&v->params[0])?v->params[0]:1;
    unsigned p1=(v->param_count>1&&v->params[1])?v->params[1]:1;
    if(v->private) {
        if(final=='h'||final=='l') {
            int on=final=='h';
            for(int i=0;i<v->param_count;i++) {
                unsigned m=v->params[i];
                if(m==25)v->cursor_visible=on;
                else if(m==7)v->wrap=on;
                else if(m==1)v->app_cursor=on;
                else if(m==4)v->insert=on;
                else if(m==47||m==1047||m==1049){if(on)vt_alt_enter(v,m==1049);else vt_alt_leave(v,m==1049);}
            }
        }
        return;
    }
    switch(final) {
    case 'A': v->cy-= (int)p0; if(v->cy<v->top)v->cy=v->top; break;
    case 'B': case 'e': v->cy+=(int)p0; if(v->cy>v->bottom)v->cy=v->bottom; break;
    case 'C': case 'a': v->cx+=(int)p0; if(v->cx>=v->cols)v->cx=v->cols-1; break;
    case 'D': v->cx-=(int)p0; if(v->cx<0)v->cx=0; break;
    case 'E': v->cx=0; v->cy+=(int)p0; if(v->cy>v->bottom)v->cy=v->bottom; break;
    case 'F': v->cx=0; v->cy-=(int)p0; if(v->cy<v->top)v->cy=v->top; break;
    case 'G': case '`': v->cx=(int)p0-1; if(v->cx<0)v->cx=0; if(v->cx>=v->cols)v->cx=v->cols-1; break;
    case 'd': v->cy=(int)p0-1; if(v->cy<0)v->cy=0; if(v->cy>=v->rows)v->cy=v->rows-1; break;
    case 'H': case 'f': v->cy=(int)p0-1; v->cx=(int)p1-1; if(v->cy<0)v->cy=0; if(v->cy>=v->rows)v->cy=v->rows-1; if(v->cx<0)v->cx=0; if(v->cx>=v->cols)v->cx=v->cols-1; break;
    case 'J': {
        unsigned mode=v->params[0];
        if(mode==2||mode==3){vt_line_reset(v->screen,v->rows*v->cols,v->bg); if(mode==3)vt_clear_scroll(v);}
        else if(mode==0){for(int x=v->cx;x<v->cols;x++){struct vt_cell *c=&v->screen[v->cy*v->cols+x];c->ch=' ';c->fg=v->fg;c->bg=v->bg;c->attr=0;}for(int r=v->cy+1;r<v->rows;r++)vt_line_reset(vt_screen_line(v,r),v->cols,v->bg);}
        else if(mode==1){for(int r=0;r<v->cy;r++)vt_line_reset(vt_screen_line(v,r),v->cols,v->bg);for(int x=0;x<=v->cx&&x<v->cols;x++){struct vt_cell *c=&v->screen[v->cy*v->cols+x];c->ch=' ';c->fg=v->fg;c->bg=v->bg;c->attr=0;}}
        break;}
    case 'K': {
        unsigned mode=v->params[0];
        if(mode==0)for(int x=v->cx;x<v->cols;x++){struct vt_cell *c=&v->screen[v->cy*v->cols+x];c->ch=' ';c->fg=v->fg;c->bg=v->bg;c->attr=0;}
        else if(mode==1)for(int x=0;x<=v->cx&&x<v->cols;x++){struct vt_cell *c=&v->screen[v->cy*v->cols+x];c->ch=' ';c->fg=v->fg;c->bg=v->bg;c->attr=0;}
        else if(mode==2)vt_line_reset(vt_screen_line(v,v->cy),v->cols,v->bg);
        break;}
    case 'L': if(v->cy>=v->top&&v->cy<=v->bottom)vt_scroll_region_down(v,v->cy,v->bottom,(int)p0); break;
    case 'M': if(v->cy>=v->top&&v->cy<=v->bottom)vt_scroll_region_up(v,v->cy,v->bottom,(int)p0); break;
    case 'S': vt_scroll_region_up(v,v->top,v->bottom,(int)p0); break;
    case 'T': vt_scroll_region_down(v,v->top,v->bottom,(int)p0); break;
    case '@': { int n=(int)p0; if(n>v->cols) n=v->cols; struct vt_cell *l=vt_screen_line(v,v->cy); for(int x=v->cols-1;x>=v->cx+n;x--)l[x]=l[x-n]; for(int x=v->cx;x<v->cx+n&&x<v->cols;x++){l[x].ch=' ';l[x].fg=v->fg;l[x].bg=v->bg;l[x].attr=0;} break; }
    case 'P': { int n=(int)p0; if(n>v->cols) n=v->cols; struct vt_cell *l=vt_screen_line(v,v->cy); for(int x=v->cx;x+n<v->cols;x++)l[x]=l[x+n]; for(int x=v->cols-n;x<v->cols;x++)if(x>=0){l[x].ch=' ';l[x].fg=v->fg;l[x].bg=v->bg;l[x].attr=0;} break; }
    case 'X': { int n=(int)p0; if(v->cx+n>v->cols)n=v->cols-v->cx; for(int x=v->cx;x<v->cx+n;x++){struct vt_cell *c=&v->screen[v->cy*v->cols+x];c->ch=' ';c->fg=v->fg;c->bg=v->bg;c->attr=0;} break; }
    case 'r': { unsigned top=p0, bottom=v->param_count>1?v->params[1]:(unsigned)v->rows; if(top<1)top=1; if(bottom>(unsigned)v->rows)bottom=(unsigned)v->rows; if(top<bottom){v->top=(int)top-1;v->bottom=(int)bottom-1;v->cx=0;v->cy=0;} break; }
    case 's': v->saved_x=v->cx;v->saved_y=v->cy;v->saved_fg=v->fg;v->saved_bg=v->bg;v->saved_attr=v->attr; break;
    case 'u': if(v->saved_x<v->cols)v->cx=v->saved_x;if(v->saved_y<v->rows)v->cy=v->saved_y;v->fg=v->saved_fg;v->bg=v->saved_bg;v->attr=v->saved_attr; break;
    case 'm': vt_sgr(v); break;
    case 'n': if(v->param_count&&v->params[0]==6){char rb[32];unsigned rn=0;rb[rn++]=27;rb[rn++]='[';unsigned rv=(unsigned)v->cy+1;char t[12];unsigned k=0;if(!rv)t[k++]='0';else while(rv){t[k++]=(char)('0'+rv%10);rv/=10;}while(k)rb[rn++]=t[--k];rb[rn++]=';';rv=(unsigned)v->cx+1;k=0;if(!rv)t[k++]='0';else while(rv){t[k++]=(char)('0'+rv%10);rv/=10;}while(k)rb[rn++]=t[--k];rb[rn++]='R';vt_reply(v,rb,rn);} else if(v->param_count&&v->params[0]==5)vt_reply(v,"\033[0n",4); break;
    case 'c': if(!v->param_count||v->params[0]==0)vt_reply(v,"\033[?6c",5); break;
    case 'h': break;
    case 'l': break;
    default: break;
    }
}
static void vt_reset(struct vt_state *v) {
    v->fg=VT_DEF_FG;v->bg=VT_DEF_BG;v->attr=0;v->top=0;v->bottom=v->rows-1;v->cx=v->cy=0;
    v->wrap=1;v->origin=0;v->insert=0;v->cursor_visible=1;v->app_cursor=0;v->parser=0;v->param_count=0;
    vt_line_reset(v->screen,v->rows*v->cols,VT_DEF_BG);
}
static void vt_char(struct vt_state *v,uint32_t cp) {
    if(cp==0)return;
    if(cp=='\a')return;
    if(cp=='\b'){if(v->cx>0)v->cx--;return;}
    if(cp=='\t'){vt_put(v,'\t');return;}
    if(cp=='\n'||cp=='\v'||cp=='\f'){vt_linefeed(v);return;}
    if(cp=='\r'){v->cx=0;return;}
    if(cp<32||cp==127)return;
    vt_put(v,cp);
}
static void vt_parse_byte(struct vt_state *v,unsigned char c) {
    if(v->utf_len) {
        if((c&0xc0)!=0x80){v->utf_len=0;vt_char(v,'?');}
        else {v->utf[v->utf_len++]=c;v->utf_cp=(v->utf_cp<<6)|(c&0x3f);if(v->utf_len==v->utf_need+1){v->utf_len=0;vt_char(v,v->utf_cp);return;}}
    }
    if(v->parser==0) {
        if(c==27){v->parser=1;return;}
        if(c<0x20||c==0x7f){vt_char(v,c);return;}
        if(c<0x80){vt_char(v,c);return;}
        if((c&0xe0)==0xc0){v->utf_len=1;v->utf_need=1;v->utf_cp=c&0x1f;v->utf[0]=c;return;}
        if((c&0xf0)==0xe0){v->utf_len=1;v->utf_need=2;v->utf_cp=c&0x0f;v->utf[0]=c;return;}
        if((c&0xf8)==0xf0){v->utf_len=1;v->utf_need=3;v->utf_cp=c&0x07;v->utf[0]=c;return;}
        vt_char(v,'?');return;
    }
    if(v->parser==1) {
        if(c=='['){v->parser=2;v->private=0;v->param_count=1;v->params[0]=0;return;}
        if(c==']'){v->parser=3;return;}
        if(c=='('||c==')'||c=='*'||c=='+'){v->parser=4;return;}
        if(c=='#'){v->parser=5;return;}
        v->parser=0;
        if(c=='7'){v->saved_x=v->cx;v->saved_y=v->cy;v->saved_fg=v->fg;v->saved_bg=v->bg;v->saved_attr=v->attr;}
        else if(c=='8'){if(v->saved_x<v->cols)v->cx=v->saved_x;if(v->saved_y<v->rows)v->cy=v->saved_y;v->fg=v->saved_fg;v->bg=v->saved_bg;v->attr=v->saved_attr;}
        else if(c=='M')vt_reverse_index(v);
        else if(c=='D')vt_linefeed(v);
        else if(c=='E')vt_newline(v);
        else if(c=='c')vt_reset(v);
        return;
    }
    if(v->parser==2) {
        if(c>=0x40&&c<=0x7e){v->parser=0;vt_csi(v,c);return;}
        if(c>='0'&&c<='9'){if(v->param_count<1)v->param_count=1;unsigned *p=&v->params[v->param_count-1];if(*p<100000)*p=*p*10+(unsigned)(c-'0');return;}
        if(c==';'){if(v->param_count<16){v->params[v->param_count++]=0;}return;}
        if(c=='?'&&v->param_count==1&&!v->params[0]&&!v->private){v->private=1;return;}
        if(c>=0x20&&c<=0x2f)return;
        if(c<0x20){vt_char(v,c);return;}
        v->parser=0;return;
    }
    if(v->parser==3) { if(c==7)v->parser=0; else if(c==27)v->parser=6; return; }
    if(v->parser==6) { v->parser=(c=='\\')?0:3; return; }
    if(v->parser==4) { v->parser=0; return; }
    if(v->parser==5) { v->parser=0; return; }
}
static void vt_feed(struct vt_state *v,const unsigned char *data,unsigned n) {
    for(unsigned i=0;i<n;i++)vt_parse_byte(v,data[i]);
    if(v->view_offset>0) { /* keep user viewport pinned while new output arrives */ }
}
/* Returns pointer to logical combined line (scrollback then current screen). width may be < cols. */
static struct vt_cell *vt_view_line(struct vt_state *v,int view_row,int *width) {
    if(view_row<0)return 0;
    int total=(int)v->scroll_count+v->rows;
    int start=total-v->rows-v->view_offset;
    int idx=start+view_row;
    if(idx<0) { *width=0; return 0; }
    if(idx<(int)v->scroll_count) {
        struct vt_line *l=&v->scroll[(v->scroll_head+VT_SCROLL_LINES-v->scroll_count+(unsigned)idx)%VT_SCROLL_LINES];
        *width=(int)l->width; return l->cells;
    }
    idx-=(int)v->scroll_count;
    if(idx>=v->rows)return 0;
    *width=v->cols; return &v->screen[idx*v->cols];
}
#endif
