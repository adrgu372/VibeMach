/* VibeDesktop native port, VibeMach 0.16.0. No Linux ABI in guest.
 * Damage union, clipping, front-to-back window ordering and cursor bitmap
 * adapted from VibeOS/user/bin/desktop3.c supplied by the project owner.
 * The original direct-framebuffer backend is replaced by bounded GPU tiles.
 */
#include "vibe/libc.h"
#include "vibe/ui.h"
#include "note_model.h"
#include "glyphs.h"
#include "unicode-glyphs.h"
#include "term_vt.h"
#include "abi/posix_calls.h"
#include "abi/audio_calls.h"
#include "abi/power_calls.h"
#ifndef SCREEN_WIDTH_MAX
#define SCREEN_WIDTH_MAX 1920
#endif
#ifndef SCREEN_HEIGHT_MAX
#define SCREEN_HEIGHT_MAX 1080
#endif
static int screen_width=SCREEN_WIDTH_MAX,screen_height=SCREEN_HEIGHT_MAX;
#define SCREEN_WIDTH screen_width
#define SCREEN_HEIGHT screen_height
#define TILE 8
_Static_assert(SCREEN_WIDTH_MAX*TILE*4<=65536,"bounded blit");
#define TITLE_BAR_HEIGHT 32
#define DOCK_HEIGHT 48
#define TOP 0
#define BOTTOM (SCREEN_HEIGHT-DOCK_HEIGHT)
#define MAX_WINDOWS 10
#define NOTES 0
#define FILES 1
#define TERM 2
#define MONITOR 3
#define NETWORK 4
#define SETTINGS 5
#define CALC 6
#define STORE 7
#define PLAYER 8
#define BROWSER 9
#define C(c) (0xff000000u|(c))
#define INK (dark_theme?C(0xe4e9ef):C(0x24364b))
#define MUTED (dark_theme?C(0xa6b1bc):C(0x63778c))
#define BLUE (dark_theme?C(0x35a5dc):C(0x2479db))
#define WHITE (dark_theme?C(0x202428):C(0xffffff))
#define PAPER (dark_theme?C(0x2a3036):C(0xf7f9fc))
#define LINE (dark_theme?C(0x414951):C(0xdce5ee))
#define SELECT (dark_theme?C(0x21485d):C(0xdcecff))
static int dark_theme=1;
#define DARK C(0x152536)
#define BGTERM C(0x17293b)
#define TGREEN C(0xa6e6cd)
#define MINW 288
#define MINH 186
#define ARR(a) (sizeof(a)/sizeof((a)[0]))
#define WORKER_ADDR VM_ANON_BASE
#define WORKER_BYTES (4*4096u)
#define TERM_CAP 8192u

typedef struct {int x0,y0,x1,y1;} damage_t;
typedef struct {int active,x,y,w,h,minimized,maximized,restore_x,restore_y,restore_w,restore_h;} window_t;
static window_t windows[MAX_WINDOWS];
static int window_order[MAX_WINDOWS],window_count,focused_window=-1;
static damage_t damage,clip;
static int mx,my,drag=-1,resize=-1,dx,dy,pressed,selecting;
static int quit,closing_note,exit_pending,menu_open;
static char panel_clock[16]="--:--";
static struct note_keys keys;
static const char *titles[MAX_WINDOWS]={"VibeStudio","VibeFiles","VibeTerm","VibeMonitor","Network Manager","System Settings","VibeCalc","VibeStore","VibePlayer","VibeWeb"};
static const char *labels[MAX_WINDOWS]={"Studio","Files","Terminal","Monitor","Network","Settings","Calculator","Store","Player","Web"};
static const uint32_t iconcolors[MAX_WINDOWS]={C(0xe4a53d),C(0x3784df),C(0x294158),C(0x369c83),C(0x3999c6),C(0x697b92),C(0x8866bd),C(0x32958a),C(0xa65278),C(0x1f7a8c)};
static unsigned pinned_mask;
static char notice[96]="Ready",notice_log[8][96];static unsigned notice_next,notice_count;static int notices_open;
enum {TRAY_NETWORK=1,TRAY_SOUND=2};
static int tray_open;
static void tray_damage(void);
static void tray_close(void);
static void request_redraw(void);
#include "compositor_core.h"
static void request_redraw(void){add_damage(0,0,SCREEN_WIDTH,SCREEN_HEIGHT);}
static int desktop_display_refresh(void);
static void window_damage(int i){if(i>=0&&i<MAX_WINDOWS){window_t *w=&windows[i];add_damage(w->x-8,w->y-8,w->w+16,w->h+20);}}
static void dock_damage(void){add_damage(0,BOTTOM,SCREEN_WIDTH,SCREEN_HEIGHT-BOTTOM);}
static void notify(const char *s){vibe_snprintf(notice,sizeof(notice),"%s",s);if(!notice_count||strcmp(notice_log[(notice_next+7)%8],notice)){vibe_snprintf(notice_log[notice_next],sizeof(notice_log[0]),"%s",notice);notice_next=(notice_next+1)%8;if(notice_count<8)notice_count++;}dock_damage();if(notices_open)request_redraw();}
static uint32_t pixels[SCREEN_WIDTH_MAX*TILE];
static int tile_y,tile_x,tile_stride;
static unsigned frames,blits;
static uint64_t painted_pixels;
#ifdef DESKTOP_HOST_TEST
extern long desktop_native(unsigned,uint64_t,uint64_t,uint64_t);
#else
static long desktop_native(unsigned n,uint64_t a,uint64_t b,uint64_t c){register uint64_t x0 asm("x0")=a,x1 asm("x1")=b,x2 asm("x2")=c,x8 asm("x8")=n;asm volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory");return (long)x0;}
#endif
static int clamp(int x,int a,int b){return x<a?a:x>b?b:x;}
static int inside(int x,int y,int rx,int ry,int w,int h){return x>=rx&&y>=ry&&x<rx+w&&y<ry+h;}
static void cpstr(char *out,unsigned cap,const char *s){if(!cap)return;unsigned n=(unsigned)strlen(s);if(n>=cap)n=cap-1;memmove(out,s,n);out[n]=0;}
static uint32_t mix(uint32_t a,uint32_t b,unsigned k){unsigned ik=255-k;return C((((((a>>16)&255)*ik+((b>>16)&255)*k+127)/255)<<16)|(((((a>>8)&255)*ik+((b>>8)&255)*k+127)/255)<<8)|(((a&255)*ik+(b&255)*k+127)/255));}
static void pixel(int x,int y,uint32_t c){if(x>=clip.x0&&x<clip.x1&&y>=clip.y0&&y<clip.y1)pixels[(y-tile_y)*tile_stride+x-tile_x]=c;}
static void alpha(int x,int y,uint32_t c,unsigned a){if(a&&x>=clip.x0&&x<clip.x1&&y>=clip.y0&&y<clip.y1){uint32_t *p=&pixels[(y-tile_y)*tile_stride+x-tile_x];*p=mix(*p,c,a);}}
/* Like bb_fill_rect in desktop3.c, all drawing intersects the dirty clip. */
static void rect(int x,int y,int w,int h,uint32_t c){damage_t r=intersect(clip,(damage_t){x,y,x+w,y+h});if(!nonempty(r))return;for(int j=r.y0;j<r.y1;j++){uint32_t *p=pixels+(j-tile_y)*tile_stride+r.x0-tile_x;for(int i=r.x0;i<r.x1;i++)*p++=c;}}
static void line(int x,int y,int x1,int y1,uint32_t c){int ax=x1-x,ay=y1-y,sx=ax<0?-1:1,sy=ay<0?-1:1;ax=ax<0?-ax:ax;ay=ay<0?-ay:ay;int err=ax-ay;for(;;){pixel(x,y,c);if(x==x1&&y==y1)break;int e=err*2;if(e>-ay){err-=ay;x+=sx;}if(e<ax){err+=ax;y+=sy;}}}
/* Solid interior uses contiguous spans; only corners need distance tests. */
static void rr_span(int x0,int x1,int y,uint32_t c,unsigned opacity){
 if(x0>=x1)return;
 uint32_t *p=pixels+(y-tile_y)*tile_stride+x0-tile_x;
 if(opacity==255){for(int x=x0;x<x1;x++)*p++=c;}
 else if(opacity){for(int x=x0;x<x1;x++,p++)*p=mix(*p,c,opacity);}
}
static void rr_corner(int x0,int x1,int py,int cx,int dy,int r,uint32_t c,unsigned opacity){
 for(int px=x0;px<x1;px++){int dx=px-cx,dd=dx*dx+dy*dy;if(dd<=(r-1)*(r-1))rr_span(px,px+1,py,c,opacity);else if(dd<r*r)rr_span(px,px+1,py,c,opacity/2);}
}
static void roundrect(int x,int y,int w,int h,int r,uint32_t c,unsigned opacity){
 if(w<=0||h<=0||!opacity)return;
 r=min_i(r,min_i(w/2,h/2));damage_t b=intersect(clip,(damage_t){x,y,x+w,y+h});if(!nonempty(b))return;
 for(int py=b.y0;py<b.y1;py++){
  if(!r||(py>=y+r&&py<y+h-r)){rr_span(b.x0,b.x1,py,c,opacity);continue;}
  int cy=py<y+r?y+r-1:y+h-r,dy=py-cy;
  rr_corner(b.x0,min_i(b.x1,x+r),py,x+r-1,dy,r,c,opacity);
  rr_span(max_i(b.x0,x+r),min_i(b.x1,x+w-r),py,c,opacity);
  rr_corner(max_i(b.x0,x+w-r),b.x1,py,x+w-r,dy,r,c,opacity);
 }
}
static void circle(int x,int y,int r,uint32_t c){roundrect(x-r,y-r,2*r+1,2*r+1,r,c,255);}
static void shadow(int x,int y,int w,int h){damage_t old=clip;damage_t bands[4]={{x-8,y-8,x+w+8,y+9},{x-8,y+9,x+9,y+h-9},{x+w-9,y+9,x+w+8,y+h-9},{x-8,y+h-9,x+w+8,y+h+10}};for(unsigned b=0;b<4;b++){clip=intersect(old,bands[b]);if(nonempty(clip))for(int i=6;i>=1;i--)roundrect(x-i,y+2-i,w+2*i,h+2*i,9+i,C(0x152d44),8+(unsigned)(6-i)*4);}clip=old;}
static int textwidth(const char *s,int mono){int n=0;while(*s){unsigned c=(unsigned char)*s++;if(c<32||c>126)c='?';n+=mono?mono_advance[c-32]:ui_advance[c-32];}return n;}
static void glyph(int x,int y,unsigned c,uint32_t color,int mono){if(c<32||c>126)c='?';unsigned w=mono?MONO_GW:UI_GW,h=mono?MONO_GH:UI_GH;const unsigned char *p=mono?mono_glyph[c-32]:ui_glyph[c-32];if(!intersects_clip(x,y,(int)w,(int)h))return;for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++){unsigned n=j*w+i,v=p[n/2];v=n&1?v&15:v>>4;if(v)alpha(x+(int)i,y+(int)j,color,v*17);}}
static void text(int x,int y,const char *s,uint32_t c,int mono){int h=mono?MONO_GH:UI_GH;if(y+h<=clip.y0||y>=clip.y1||!nonempty(clip))return;for(;*s;s++){unsigned ch=(unsigned char)*s;if(ch<32||ch>126)ch='?';glyph(x,y,ch,c,mono);x+=mono?mono_advance[ch-32]:ui_advance[ch-32];if(x>=clip.x1)break;}}
static uint32_t utf8_cp(const char **pp,const char *end){
    const unsigned char *p=(const unsigned char *)*pp;if(!p||p>=(const unsigned char*)end)return 0;
    unsigned char c=*p++;uint32_t cp=c;int k=0;
    if((c&0xe0)==0xc0&&p<(const unsigned char*)end){cp=c&31;k=1;}
    else if((c&0xf0)==0xe0&&p+1<(const unsigned char*)end){cp=c&15;k=2;}
    else if((c&0xf8)==0xf0&&p+2<(const unsigned char*)end){cp=c&7;k=3;}
    else if(c>=0x80){cp='?';}
    for(int i=0;i<k;i++){if(p>=(const unsigned char*)end||(*p&0xc0)!=0x80){cp='?';p=(const unsigned char*)*pp+1;break;}cp=(cp<<6)|(*p++&63);}
    *pp=(const char*)p;return cp;
}
static uint32_t note_fold_cp(uint32_t cp){
    switch(cp){
    case 0x00c0:case 0x00c1:case 0x00c2:case 0x00c3:case 0x00c4:case 0x00c5:return 'A';
    case 0x00e0:case 0x00e1:case 0x00e2:case 0x00e3:case 0x00e4:case 0x00e5:return 'a';
    case 0x00c7:return 'C';case 0x00e7:return 'c';case 0x010c:return 'C';case 0x010d:return 'c';
    case 0x00c8:case 0x00c9:case 0x00ca:case 0x00cb:return 'E';case 0x00e8:case 0x00e9:case 0x00ea:case 0x00eb:return 'e';
    case 0x00cc:case 0x00cd:case 0x00ce:case 0x00cf:return 'I';case 0x00ec:case 0x00ed:case 0x00ee:case 0x00ef:return 'i';
    case 0x00d1:return 'N';case 0x00f1:return 'n';case 0x00d2:case 0x00d3:case 0x00d4:case 0x00d5:case 0x00d6:return 'O';
    case 0x00f2:case 0x00f3:case 0x00f4:case 0x00f5:case 0x00f6:return 'o';case 0x015e:return 'S';case 0x015f:return 's';
    case 0x00d9:case 0x00da:case 0x00db:case 0x00dc:return 'U';case 0x00f9:case 0x00fa:case 0x00fb:case 0x00fc:return 'u';case 0x0162:return 'T';case 0x0163:return 't';
    case 0x00dd:return 'Y';case 0x00fd:return 'y';default:return cp;
    }
}
static void glyph_cp(int x,int y,uint32_t cp,uint32_t color,int mono){
    if(cp>=32&&cp<=126){glyph(x,y,cp,color,mono);return;}
    if(cp=='\t'){glyph(x,y,' ',color,mono);return;}
    const struct uni_glyph *g=uni_find(cp);
    if(g){
        if(!intersects_clip(x,y,8,17))return;
        for(unsigned j=0;j<17;j++)for(unsigned i=0;i<8;i++){
            unsigned n=j*8+i,v=g->bits[n/2];v=(n&1)?(v&15):(v>>4);
            if(v)alpha(x+(int)i,y+(int)j,color,v*17);
        }
        return;
    }
    uint32_t f=note_fold_cp(cp);
    if(f!=cp&&f>=32&&f<=126)glyph(x,y,f,color,mono);
    else glyph(x,y,'?',color,mono);
}
static const char *note_cp_ptr(const char *p,const char *end){
    if(p>=end)return end;
    const char *q=p;utf8_cp(&q,end);return q;
}
static void center(int x,int y,int w,const char *s,uint32_t c){text(x+(w-textwidth(s,0))/2,y,s,c,0);}
static void button(int x,int y,int w,const char *s,int primary){roundrect(x,y,w,24,5,primary?BLUE:LINE,255);center(x,y+3,w,s,primary?C(0xffffff):INK);}
static void icon(int i,int x,int y,int s){roundrect(x,y,s,s,9,iconcolors[i],255);int a=x+8,b=y+8,w=s-16;switch(i){case NOTES:roundrect(a,b,w,w,3,C(0xffffff),255);for(int k=0;k<3;k++)rect(a+3,b+5+5*k,w-6,1,C(0xb18a3d));break;case FILES:roundrect(a,b+3,w,w-3,3,C(0xcfe8ff),255);roundrect(a,b,w/2,8,2,C(0xe7f4ff),255);break;case TERM:roundrect(a,b,w,w,3,C(0x102234),255);line(a+3,b+5,a+7,b+9,TGREEN);line(a+7,b+9,a+3,b+13,TGREEN);rect(a+10,b+13,8,2,TGREEN);break;case MONITOR:for(int k=0;k<3;k++)rect(a+k*7,b+w-(k+1)*5,4,(k+1)*5,C(0xffffff));break;case NETWORK:for(int k=0;k<4;k++)rect(a+k*5,b+w-(k+1)*4,3,(k+1)*4,C(0xffffff));break;case CALC:rect(a,b,w,w,C(0x253547));for(int k=0;k<4;k++)rect(a+3+(k%2)*6,b+3+(k/2)*6,4,4,C(0xe4eff7));break;case STORE:rect(a,b+3,w,w-3,C(0xe4eff7));rect(a+w/3,b,w/3,5,C(0xe4eff7));rect(a+w/2-1,b+6,3,w-7,C(0x32958a));break;case PLAYER:roundrect(a,b,w,w,3,C(0x30212e),255);for(int k=0;k<w-6;k++)rect(a+4+k,b+3+k/2,1,w-6-k,C(0xffffff));break;case BROWSER:roundrect(a,b,w,w,3,C(0xe8f6ff),255);circle(x+s/2,y+s/2,s/3,C(0x1f7a8c));circle(x+s/2,y+s/2,s/7,C(0xe8f6ff));break;case SETTINGS:circle(x+s/2,y+s/2,s/4,C(0xe1e8ef));circle(x+s/2,y+s/2,s/8,iconcolors[i]);break;}}

/* Document model from VibeNote 0.1. No framebuffer ownership in the client. */
static struct note doc;
static char note_path[64]="/disk/notepad.txt",note_status[96]="Ready";
static int note_exists,note_safe=1;static uint64_t note_inode;
static long studio_child=-1;static int studio_building,studio_ready;
static char studio_src[64],studio_output[64];static char *studio_snapshot;static unsigned studio_cap,studio_len;
static void note_msg(const char *s){cpstr(note_status,sizeof(note_status),s);window_damage(NOTES);}
static void note_dims(void){window_t *w=&windows[NOTES];note_cols=(unsigned)max_i(1,(w->w-58)/8);note_rows=(unsigned)max_i(1,(w->h-114)/17);note_visible(&doc);}
static int note_load(const char *p){
    if(studio_child>=0){note_msg("Build or run in progress.");return -1;}
    if(doc.modified){note_msg("Save changes before opening another file.");return -1;}
    struct vm_stat st;int present=!vibe_lstat(p,&st);
    if(!present&&vibe_errno!=2){note_msg("Cannot inspect file.");return -1;}
    char *buf=0;unsigned n=0;
    if(present){
        if((st.mode&0170000u)!=0100000u){note_msg("Not a regular text file.");return -1;}
        if(st.size>NOTE_MAX){note_msg("File exceeds the 4 MiB editor limit.");return -1;}
        long f=vibe_open(p,VM_O_READ);if(f<0){note_msg("Cannot open file.");return -1;}
        unsigned sz=(unsigned)st.size;buf=(char*)vibe_malloc(sz+1);
        if(!buf){vibe_close((unsigned)f);note_msg("Out of memory.");return -1;}
        while(n<sz){long r=vibe_read((unsigned)f,buf+n,sz-n);if(r<0){vibe_close((unsigned)f);vibe_free(buf);note_msg("Read failed.");return -1;}if(!r)break;n+=(unsigned)r;}
        if(vibe_close((unsigned)f)){vibe_free(buf);note_msg("Close failed.");return -1;}
        if(n>=3&&(unsigned char)buf[0]==0xef&&(unsigned char)buf[1]==0xbb&&(unsigned char)buf[2]==0xbf){memmove(buf,buf+3,n-3);n-=3;}
        unsigned w=0;for(unsigned i=0;i<n;i++){
            unsigned char c=(unsigned char)buf[i];
            if(c=='\r'){if(i+1<n&&buf[i+1]=='\n')continue;buf[w++]='\n';}
            else if(c==0){vibe_free(buf);note_msg("Binary file not supported.");return -1;}
            else buf[w++]=(char)c;
        }
        n=w;buf[n]=0;
        if(!note_utf8_valid(buf,n)){vibe_free(buf);note_msg("Invalid UTF-8 text.");return -1;}
    }
    if(note_reserve(&doc,n)){if(buf)vibe_free(buf);note_msg("Out of memory.");return -1;}
    if(n)memcpy(doc.data,buf,n);
    if(buf)vibe_free(buf);
    doc.data[n]=0;doc.len=n;doc.pos=doc.mark=doc.top=doc.left=0;doc.top_valid=0;doc.modified=0;
    note_exists=present;note_inode=present?st.inode:0;note_safe=1;cpstr(note_path,sizeof(note_path),p);closing_note=0;
    note_sync_top(&doc,0);
    note_msg(present?"Opened from disk.":"New document - Ctrl+S to save.");
    window_damage(NOTES);return 0;
}
static long note_save_stream(const char *path,const char *data,unsigned len){
    long fd=desktop_native(VM_SYS_OPEN_COMPAT,(uintptr_t)path,VM_O_WRITE|VM_O_CREATE|VM_O_TRUNC,0644);
    if(fd<0)return fd;
    unsigned off=0;
    while(off<len){unsigned chunk=len-off>65536?65536:len-off;long r=desktop_native(43,(uint64_t)fd,(uintptr_t)(data+off),chunk);if(r<0){desktop_native(41,(uint64_t)fd,0,0);return r;}off+=(unsigned)r;}
    long f=desktop_native(51,(uint64_t)fd,0,0);long c=desktop_native(41,(uint64_t)fd,0,0);
    return f<0?f:c;
}
static int note_save(void){
    if(studio_child>=0){note_msg("Build or run in progress.");return -1;}
    if(!note_safe){note_msg("Open a valid document first.");return -1;}
    struct vm_stat st;int r=vibe_lstat(note_path,&st);
    if((r&&vibe_errno!=2)||(note_exists&&(r||(st.mode&0170000u)!=0100000u||st.inode!=note_inode))||(!note_exists&&!r)){note_msg("Target changed. Reopen before saving.");return -1;}
    const char *data=doc.data?doc.data:"";
    long rc;
    if(doc.len>200000)rc=note_save_stream(note_path,data,doc.len);
    else rc=desktop_native(note_exists?58:52,(uintptr_t)note_path,(uintptr_t)data,doc.len);
    if(rc<0){vibe_snprintf(note_status,sizeof(note_status),"Save failed (%d).",(int)-rc);window_damage(NOTES);return -1;}
    note_exists=1;if(!vibe_lstat(note_path,&st))note_inode=st.inode;else note_safe=0;
    doc.modified=0;closing_note=0;
    vibe_snprintf(note_status,sizeof(note_status),"Saved %u bytes to EXT4.",doc.len);
    vibe_printf("[DESKTOP] NOTE SAVED %u bytes: %s\n",doc.len,note_path);window_damage(NOTES);
    return note_safe?0:-1;
}
/* VibeStudio uses the native compiler and child wait API directly, no shell. */
static int studio_c(void){size_t n=strlen(note_path);return n>7&&!strncmp(note_path,"/disk/",6)&&!strcmp(note_path+n-2,".c");}
static int studio_current(void){return studio_ready&&!doc.modified&&doc.data&&studio_snapshot&&!strcmp(note_path,studio_src)&&doc.len==studio_len&&!memcmp(doc.data,studio_snapshot,studio_len);}
static void studio_new(void){if(!note_load("/disk/main.c")&&!note_exists){const char *sample="int main(void) {\n    return 7;\n}\n";note_assign(&doc,sample,(unsigned)strlen(sample));doc.modified=1;note_dims();note_msg("New C program. Build saves the source.");}}
static void studio_build_mode(int musl){
    if(studio_child>=0){note_msg("Build or run in progress.");return;}
    if(!studio_c()){note_msg("Open a .c file or click New C.");return;}
    if(note_save())return;
    struct vm_stat st;
    if(vibe_lstat("/usr/bin/cc",&st)){note_msg("Native compiler missing. Use full developer build.");return;}
    studio_ready=0;studio_output[0]=0;
    for(unsigned i=1;i<=999;i++){int n=vibe_snprintf(studio_output,sizeof(studio_output),"%s.out.%u",note_path,i);if(n<0||n>=64){note_msg("Source path too long for output.");return;}if(vibe_lstat(studio_output,&st)){if(vibe_errno==2)break;note_msg("Cannot inspect output.");return;}if(i==999){note_msg("Remove old build outputs.");return;}}
    cpstr(studio_src,sizeof(studio_src),note_path);studio_len=doc.len;if(studio_cap<doc.len+1){char *ns=(char*)vibe_realloc(studio_snapshot,doc.len+1);if(!ns){note_msg("Out of memory.");return;}studio_snapshot=ns;studio_cap=doc.len+1;}if(doc.len)memcpy(studio_snapshot,doc.data,doc.len);
    char *args[]={"/usr/bin/cc",studio_src,"-o",studio_output,0};
    char *full[]={"/usr/bin/cc","--musl",studio_src,"-o",studio_output,0};
    studio_child=vibe_spawn(args[0],musl?full:args,0);
    if(studio_child<0){note_msg("Cannot spawn native compiler.");return;}
    studio_building=1;note_msg("Building... compiler output on system console.");
}
static int studio_makefile(void){
    size_t n=strlen(note_path);
    return n>=14&&!strncmp(note_path,"/disk/",6)&&
        (!strcmp(note_path+n-9,"/Makefile")||!strcmp(note_path+n-9,"/makefile"));
}
static void studio_make(int run){
    if(studio_child>=0){note_msg("Build or run in progress.");return;}
    if(!studio_makefile()){note_msg("Open a Makefile in Files first.");return;}
    if(doc.modified&&note_save())return;
    if(!note_exists){note_msg("Save the Makefile first.");return;}
    char dir[64];cpstr(dir,sizeof(dir),note_path);dir[strlen(dir)-9]=0;
    struct vm_stat st;
    if(vibe_lstat("/disk/apps/make/4.4.1/main",&st)){note_msg("Install the unix package first.");return;}
    char *args[]={"/bin/vibepkg","run","make","-C",dir,"-j2","-f",note_path,run?"run":0,0};
    char *env[]={"PATH=/bin:/sbin:/usr/bin:/disk:/disk/bin","TERM=vt100","HOME=/disk",0};
    studio_ready=0;studio_child=vibe_spawn(args[0],args,env);
    if(studio_child<0){note_msg("Cannot start VPKG.");return;}
    studio_building=run?3:2;
    note_msg(run?"Make run in progress. See console.":"Building with make -j2. See console.");
}
static void studio_project(void){
    if(!note_load("/disk/project/Makefile")&&!note_exists)note_msg("Open your own Makefile in Files or save a new one.");
}
static void studio_build(void){if(studio_makefile())studio_make(0);else studio_build_mode(0);}
static void studio_run(void){
    if(studio_makefile()){studio_make(1);return;}
    if(studio_child>=0){note_msg("Build or run in progress.");return;}
    if(!studio_current()){note_msg("Build the current source successfully first.");return;}
    char *args[]={studio_output,0};studio_child=vibe_spawn(args[0],args,0);
    if(studio_child<0){note_msg("Cannot launch output.");return;}
    studio_building=0;note_msg("Running... output on system console.");
}
static void studio_poll(void){
    if(studio_child<0)return;
    long r=desktop_native(VM_SYS_WAIT_NOHANG,(uint64_t)studio_child,0,0);if(r==-11)return;
    studio_child=-1;
    if(studio_building>=2){vibe_snprintf(note_status,sizeof(note_status),"Make%s %s, exit %ld (console for logs)",studio_building==3?" run":"",r?"failed":"OK",r);}
    else if(studio_building){struct vm_stat st;studio_ready=r==0&&!vibe_lstat(studio_output,&st)&&(st.mode&0170000u)==0100000u;vibe_snprintf(note_status,sizeof(note_status),"Build %s; exit %ld (console for logs)",studio_ready?"OK":"failed",r);}
    else vibe_snprintf(note_status,sizeof(note_status),"Run exit status %ld (console for output)",r);
    window_damage(NOTES);
}
static int note_lang(void){
    const char *n=note_path;size_t l=strlen(n);
    if(l>=2&&(!strcmp(n+l-2,".c")||!strcmp(n+l-2,".h")))return 1;
    if(l>=3&&(!strcmp(n+l-3,".cc")||!strcmp(n+l-3,".rs")))return 1;
    if(l>=4&&(!strcmp(n+l-4,".cpp")||!strcmp(n+l-4,".hpp")))return 1;
    if(l>=3&&!strcmp(n+l-3,".sh"))return 2;
    if(l>=5&&!strcmp(n+l-5,".json"))return 4;
    if(l>=8&&(!strcmp(n+l-8,"/Makefile")||!strcmp(n+l-8,"/makefile")))return 3;
    return 0;
}
static int note_word(unsigned char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='_';}
static uint32_t note_kw_color(int lang,const char *w,unsigned n){
    static const char *ck[]={"auto","break","case","char","const","continue","default","do","double","else","enum","extern","float","for","goto","if","inline","int","long","register","return","short","signed","sizeof","static","struct","switch","typedef","union","unsigned","void","volatile","while","include","define","ifdef","ifndef","endif","size_t","uint32_t","int32_t","uint64_t","int64_t","NULL"};
    static const char *sk[]={"if","then","else","elif","fi","for","while","do","done","case","esac","in","function","export","local","return","echo","cd","exit","read","test"};
    static const char *mk[]={"include","ifeq","ifneq","ifdef","ifndef","else","endif","define","endef","export","override","all","clean"};
    static const char *js[]={"true","false","null","function","const","let","var","return","if","else","for","while","new","this"};
    const char **tab=lang==1?ck:lang==2?sk:lang==3?mk:lang==4?js:0;unsigned count=lang==1?sizeof(ck)/sizeof(ck[0]):lang==2?sizeof(sk)/sizeof(sk[0]):lang==3?sizeof(mk)/sizeof(mk[0]):sizeof(js)/sizeof(js[0]);
    for(unsigned i=0;i<count;i++){const char *k=tab[i];unsigned j=0;while(j<n&&k[j]&&w[j]==k[j])j++;if(j==n&&k[j]==0)return C(0x79b8ff);}
    return INK;
}
static void draw_note(window_t *w){
    int x=w->x+1,y=w->y+TITLE_BAR_HEIGHT+1,b=w->y+w->h-25;
    rect(x,y,w->w-2,52,PAPER);button(x+9,y+6,72,"Save",1);button(x+90,y+6,76,"New C",studio_child<0);
    button(x+172,y+6,76,studio_makefile()?"Make -j2":"Build",(studio_c()||studio_makefile())&&studio_child<0);
    button(x+254,y+6,76,"Run",(studio_current()||studio_makefile())&&studio_child<0);
    button(x+336,y+6,118,"Build musl",studio_c()&&studio_child<0);
    if(w->w>=570)button(x+461,y+6,100,"Project",studio_child<0);
    text(x+10,y+32,note_path,MUTED,0);rect(x,y+51,w->w-2,1,LINE);
    rect(x,y+52,36,b-y-52,PAPER);rect(x+36,y+52,1,b-y-52,LINE);
    int tx=x+44,ty=y+56;damage_t old=clip;clip=intersect(clip,(damage_t){x,y+52,w->x+w->w-5,b});
    unsigned start=note_min(doc.pos,doc.mark),end=note_max(doc.pos,doc.mark);
    int lang=note_lang();
    unsigned last_row=doc.data?note_row(&doc,doc.len):0;
    for(unsigned row=0;row<note_rows;row++){
        unsigned rr=doc.top+row;if(rr>last_row)break;
        unsigned p=note_line_off(&doc,rr),stop=note_end(&doc,p);
        char num[12];vibe_snprintf(num,sizeof(num),"%u",rr+1);text(x+5,ty+(int)row*17,num,rr==note_row(&doc,doc.pos)&&focused_window==NOTES?BLUE:MUTED,1);
        int in_block=0,in_str=0,line_comment=0;char quote=0;int seen=0;
        unsigned at=p,col=0,span_end=0;uint32_t span_color=INK;
        while(at<stop){
            if(at>=span_end){
                const char *cp_ptr=doc.data+at;uint32_t cp;
                if((unsigned char)doc.data[at]<0x80){cp=(unsigned char)doc.data[at];cp_ptr=doc.data+at+1;}
                else cp=utf8_cp(&cp_ptr,doc.data+stop);
                (void)cp;
                unsigned char ch=(unsigned char)doc.data[at];
                span_end=at+1;span_color=INK;
                if(in_block){span_color=C(0x6f9eb8);if(ch=='*'&&at+1<stop&&doc.data[at+1]=='/'){span_end=at+2;in_block=0;}}
                else if(line_comment){span_color=C(0x6f9eb8);span_end=stop;}
                else if(in_str){span_color=C(0x8fd18a);if(ch=='\\'&&at+1<stop)span_end=at+2;else{if(ch==(unsigned char)quote)in_str=0;span_end=(unsigned)(note_cp_ptr(doc.data+at,doc.data+stop)-doc.data);}}
                else if((lang==1||lang==2||lang==4)&&ch=='/'&&at+1<stop&&doc.data[at+1]=='/'){line_comment=1;span_color=C(0x6f9eb8);span_end=stop;}
                else if(lang==1&&ch=='/'&&at+1<stop&&doc.data[at+1]=='*'){in_block=1;span_color=C(0x6f9eb8);span_end=at+2;}
                else if(ch=='#'&&(lang==2||(lang==1&&!seen))){line_comment=1;span_color=C(0xc792ea);span_end=stop;}
                else if((lang==1&&(ch=='"'||ch=='\''))||(lang==2&&(ch=='"'||ch=='\''))||(lang==4&&ch=='"')){in_str=1;quote=(char)ch;span_color=C(0x8fd18a);span_end=(unsigned)(note_cp_ptr(doc.data+at,doc.data+stop)-doc.data);}
                else if((lang==1||lang==4)&&ch>='0'&&ch<='9'){unsigned q=at+1;while(q<stop&&(note_word((unsigned char)doc.data[q])||doc.data[q]=='.'))q++;span_end=q;span_color=C(0xe0a458);}
                else if((lang==1||lang==2||lang==3||lang==4)&&note_word(ch)&&!(ch>='0'&&ch<='9')){unsigned q=at+1;while(q<stop&&note_word((unsigned char)doc.data[q]))q++;span_end=q;span_color=note_kw_color(lang,doc.data+at,q-at);}
            }
            unsigned startbyte=at;const char *nq=doc.data+at;uint32_t cp;
            if((unsigned char)doc.data[at]<0x80)cp=(unsigned char)doc.data[at++];else cp=utf8_cp(&nq,doc.data+stop),at=(unsigned)(nq-doc.data);
            if(cp!=' '&&cp!='\t'&&cp!='\r'&&cp!='\n')seen=1;
            if(col>=doc.left&&col-doc.left<note_cols){
                int px=tx+(int)(col-doc.left)*8,py=ty+(int)row*17;
                unsigned prev=startbyte;
                if(prev>=start&&prev<end)rect(px,py,8,17,SELECT);
                if(cp!='\t')glyph_cp(px,py,cp,span_color,1);
                if(doc.data&&doc.pos==prev&&(focused_window==NOTES))rect(px,py+1,1,15,BLUE);
            }
            col++;
        }
        if(doc.data&&doc.pos==stop&&focused_window==NOTES){
            unsigned c=note_col_in_line(&doc,stop);
            if(c>=doc.left&&c-doc.left<note_cols)rect(tx+(int)(c-doc.left)*8,ty+(int)row*17+1,1,15,BLUE);
        }
    }
    clip=old;rect(x,b,w->w-2,24,PAPER);rect(x,b,w->w-2,1,LINE);
    text(x+8,b+3,note_status,doc.modified?C(0x9a651b):MUTED,0);
    const char *tag=lang==1?"UTF-8 | C":lang==2?"UTF-8 | Shell":lang==3?"UTF-8 | Make":lang==4?"UTF-8 | JSON":"UTF-8";
    int tw=textwidth(tag,0);text(x+w->w-14-tw,b+3,tag,MUTED,0);
}

/* Native file manager: directory enumeration, navigation and opening text. */
#define FILE_MAX 64
struct file_entry{char name[64];uint64_t size;unsigned mode;};
static struct file_entry files[FILE_MAX];
static uint64_t selected_mask;
static unsigned file_count,file_sel,file_top;static char file_path[64]="/disk",file_status[96]="";
static long dir_read(unsigned f,char *p,unsigned n){return desktop_native(45,f,(uintptr_t)p,n);}
static int joinpath(char *out,const char *base,const char *name){unsigned a=(unsigned)strlen(base),b=(unsigned)strlen(name);if(!a||a+b+(a>1)>=64)return -1;memcpy(out,base,a);if(a>1)out[a++]='/';memcpy(out+a,name,b+1);return 0;}
static void files_refresh(void){long f=vibe_open(file_path,VM_O_READ);file_count=file_top=0;file_sel=FILE_MAX;selected_mask=0;if(f<0){cpstr(file_status,sizeof(file_status),"Cannot open directory.");window_damage(FILES);return;}char name[64],path[64];long n=0;while(file_count<FILE_MAX&&(n=dir_read((unsigned)f,name,sizeof(name)-1))>0){if(n>=64)break;name[n]=0;if(!strcmp(name,".")||!strcmp(name,"..")||joinpath(path,file_path,name))continue;struct file_entry *e=&files[file_count++];cpstr(e->name,sizeof(e->name),name);struct vm_stat st;if(vibe_stat(path,&st)){e->size=0;e->mode=0;}else{e->size=st.size;e->mode=st.mode;}}vibe_close((unsigned)f);if(n<0)vibe_snprintf(file_status,sizeof(file_status),"Read error %d",(int)n);else vibe_snprintf(file_status,sizeof(file_status),file_count==FILE_MAX?"%u entries (limit)":"%u items",file_count);window_damage(FILES);}
static unsigned file_rows(void){return (unsigned)max_i(1,(windows[FILES].h-123)/23);}
static void files_visible(void){if(file_sel<file_top)file_top=file_sel;if(file_sel>=file_top+file_rows())file_top=file_sel-file_rows()+1;}
static void files_up(void){if(!strcmp(file_path,"/"))return;unsigned n=(unsigned)strlen(file_path);while(n>1&&file_path[n-1]!='/')n--;file_path[n>1?n-1:1]=0;files_refresh();}
static void open_window(int);
static void files_open(void){if(file_sel>=file_count)return;char p[64];if(joinpath(p,file_path,files[file_sel].name))return;if((files[file_sel].mode&0170000u)==0040000u){cpstr(file_path,sizeof(file_path),p);files_refresh();return;}if(note_load(p)){open_window(NOTES);return;}open_window(NOTES);}
static void draw_files(window_t *w){int x=w->x+1,y=w->y+TITLE_BAR_HEIGHT+1,b=w->y+w->h-25;rect(x,y,w->w-2,41,PAPER);button(x+7,y+6,44,"Up",0);button(x+56,y+6,69,"Open",1);button(x+130,y+6,75,"Refresh",0);rect(x,y+40,w->w-2,1,LINE);text(x+10,y+44,file_path,MUTED,0);int ty=y+65;for(unsigned j=0;j<file_rows()&&file_top+j<file_count;j++){unsigned i=file_top+j;struct file_entry *e=&files[i];int py=ty+(int)j*23;if(py+22>b)break;rect(x+6,py,w->w-14,22,i==file_sel?C(0xdcecff):j%2?PAPER:WHITE);int dir=(e->mode&0170000u)==0040000u;if(dir){roundrect(x+13,py+6,15,11,2,C(0x4c9ce7),255);rect(x+13,py+4,7,3,C(0x4c9ce7));}else{roundrect(x+15,py+4,11,14,2,C(0xc4d2e0),255);rect(x+17,py+8,7,1,WHITE);}damage_t old=clip;clip=intersect(clip,(damage_t){x+34,py,x+w->w-78,py+22});text(x+34,py+2,e->name,INK,0);clip=old;char s[20];if(dir)cpstr(s,sizeof(s),"Folder");else if(e->size>=1048576)vibe_snprintf(s,sizeof(s),"%llu MiB",(unsigned long long)(e->size>>20));else if(e->size>=1024)vibe_snprintf(s,sizeof(s),"%u KiB",(unsigned)(e->size>>10));else vibe_snprintf(s,sizeof(s),"%u B",(unsigned)e->size);text(x+w->w-71,py+3,s,MUTED,0);}rect(x,b,w->w-2,24,PAPER);rect(x,b,w->w-2,1,LINE);text(x+9,b+3,file_status,MUTED,0);}

/* Interactive VibeTerm: real PTY master owned by the desktop process.
 * The master fd is nonblocking; the main loop drains output into the VT
 * emulator and queues keyboard bytes when the line discipline is full. */
static struct vt_state term;
static int term_active,term_dead;
static unsigned term_fd=~0u;
static long term_child=-1;
static unsigned char term_out[1024];
static unsigned term_out_r,term_out_w,term_out_n;
static void term_msg(const char *s){
    if(!term_active){vt_init(&term,40,12);term_active=1;}
    while(*s){const char *e=s;while(*e&&*e!='\n')e++;vt_feed(&term,(const unsigned char*)s,(unsigned)(e-s));if(*e=='\n')vt_feed(&term,(const unsigned char*)"\r\n",2);s=*e?e+1:e;}
    window_damage(TERM);
}
static void term_flush_out(void){
    if(term_fd==~0u||!term_out_n)return;
    while(term_out_n){
        unsigned chunk=term_out_w>=term_out_r?(unsigned)(sizeof(term_out)-term_out_w):term_out_r-term_out_w;
        if(!chunk)chunk=(unsigned)(sizeof(term_out)-term_out_r);
        if(!chunk)break;
        if(chunk>term_out_n)chunk=term_out_n;
        long r=vibe_write(term_fd,term_out+term_out_r,chunk);
        if(r>0){term_out_r=(term_out_r+(unsigned)r)%sizeof(term_out);term_out_n-=(unsigned)r;}
        else if(vibe_errno==11)break;else{term_out_n=0;break;}
    }
}
static void term_send_raw(const char *s,unsigned n){
    term_flush_out();
    while(n&&term_fd!=~0u){
        if(!term_out_n){
            long r=vibe_write(term_fd,s,n);if(r>0){s+=r;n-=(unsigned)r;continue;}
            if(vibe_errno!=11)break;
        }
        if(!term_out_n){term_out_r=term_out_w=0;}
        while(n&&term_out_n<(unsigned)sizeof(term_out)){
            term_out[term_out_w]=*s++;term_out_w=(term_out_w+1)%sizeof(term_out);term_out_n++;n--;
        }
        term_flush_out();break;
    }
}
static void term_sync_size(void){
    window_t *w=&windows[TERM];if(!w->w||!w->h)return;
    int cols=(w->w-18)/8;if(cols<2)cols=2;if(cols>(int)VT_MAX_COLS)cols=(int)VT_MAX_COLS;
    int rows=(w->h-TITLE_BAR_HEIGHT-14)/17;if(rows<2)rows=2;
    if(!term_active){vt_init(&term,cols,rows);term_active=1;}
    else if(cols!=term.cols||rows!=term.rows){vt_resize(&term,cols,rows);if(term_fd!=~0u){struct vm_winsize ws={(uint16_t)rows,(uint16_t)cols,0,0};vibe_tty_setsize(term_fd,&ws);}}
}
static void term_start(void){
    if(term_child>=0)return;
    if(term.alt_active)vt_alt_leave(&term,0);
    term_sync_size();
    unsigned fd[2];
    if(vibe_pty_open(fd)){term_msg("Cannot allocate PTY.\n");return;}
    term_sync_size();
    struct vm_winsize ws={(uint16_t)term.rows,(uint16_t)term.cols,0,0};vibe_tty_setsize(fd[0],&ws);
    struct vm_termios tio={VM_TTY_ICANON|VM_TTY_ECHO|VM_TTY_ICRNL|VM_TTY_ONLCR,127,21,4,0};vibe_tcsetattr(fd[0],&tio);
    desktop_native(VM_SYS_POSIX_FCNTL,(uint64_t)fd[0],VM_F_SETFL,VM_FL_NONBLOCK);
    char *argv[]={"/bin/sh",0};
    char *env[]={"TERM=vt100","PATH=/bin:/sbin:/usr/bin:/disk:/disk/bin","HOME=/disk",0};
    long child=vibe_spawn_terminal(argv[0],argv,env,fd[1]);
    vibe_close(fd[1]);
    if(child<0){vibe_close(fd[0]);term_msg("Cannot start shell.\n");return;}
    term_fd=fd[0];term_child=child;term_dead=0;term_out_r=term_out_w=term_out_n=0;term.view_offset=0;
    window_damage(TERM);
}
static void term_poll(void){
    if(!term_active)return;
    int changed=0;
    if(term_fd!=~0u){
        char buf[1024];
        for(unsigned k=0;k<8;k++){
            long r=vibe_read(term_fd,buf,sizeof(buf));
            if(r>0){vt_feed(&term,(const unsigned char*)buf,(unsigned)r);changed=1;if(r<(long)sizeof(buf))break;}
            else if(r<0&&vibe_errno==11)break;
            else break;
        }
        term_flush_out();
        if(term.reply_len){term_send_raw(term.reply,term.reply_len);term.reply_len=0;}
    }
    if(term_child>=0){
        long rc=desktop_native(VM_SYS_WAIT_NOHANG,(uint64_t)term_child,0,0);
        if(rc!=-11){
            if(term_fd!=~0u){char b[256];long r;while((r=vibe_read(term_fd,b,sizeof(b)))>0){vt_feed(&term,(const unsigned char*)b,(unsigned)r);changed=1;}vibe_close(term_fd);term_fd=~0u;}
            term_child=-1;term_dead=1;
            {const char *msg="\r\n[Shell ended. Press Enter to restart.]\r\n";vt_feed(&term,(const unsigned char*)msg,(unsigned)strlen(msg));}changed=1;
            if(exit_pending)quit=1;
        }
    }
    if(changed)window_damage(TERM);
}
static void term_scroll(int delta){
    int max=(int)term.scroll_count;if(max<0)max=0;
    int v=term.view_offset+delta;if(v<0)v=0;if(v>max)v=max;
    if(v!=term.view_offset){term.view_offset=v;window_damage(TERM);}
}
static void term_key(unsigned code,int value){
    if(value!=1&&value!=2)return;
    if(term_child<0){if((code==28||code==96)&&value==1)term_start();return;}
    const char *seq=0;char c=0;
    if(keys.ctrl&&!keys.alt&&code>=16&&code<=53){
        char ch=note_ascii(code,0,0);
        if(ch>='a'&&ch<='z')c=(char)(ch-'a'+1);
        else if(ch>='A'&&ch<='Z')c=(char)(ch-'A'+1);
    }
    if(!c&&!keys.ctrl&&!keys.alt){char ch=note_ascii(code,keys.shift,keys.caps);if(ch&&ch!='\n')c=ch;}
    if(code==1){seq="\033";}
    else if(code==28||code==96){seq="\r";}
    else if(code==14){seq="\177";}
    else if(code==111){seq="\033[3~";}
    else if(code==15){seq="\t";}
    else if(code==103){seq=term.app_cursor?"\033OA":"\033[A";}
    else if(code==108){seq=term.app_cursor?"\033OB":"\033[B";}
    else if(code==105){seq=term.app_cursor?"\033OD":"\033[D";}
    else if(code==106){seq=term.app_cursor?"\033OC":"\033[C";}
    else if(code==102){seq=term.app_cursor?"\033OH":"\033[H";}
    else if(code==107){seq=term.app_cursor?"\033OF":"\033[F";}
    else if(code==104){if(keys.shift){term_scroll(term.rows);return;}seq="\033[5~";}
    else if(code==109){if(keys.shift){term_scroll(-term.rows);return;}seq="\033[6~";}
    else if(code==110){seq="\033[2~";}
    else if(code>=59&&code<=68){unsigned n=(unsigned)code-59;if(n<4){const char *f[]={"\033OP","\033OQ","\033OR","\033OS"};seq=f[n];}else if(n<10){const char *f[]={"\033[15~","\033[17~","\033[18~","\033[19~","\033[20~","\033[21~"};seq=f[n-4];}}
    if(seq)term_send_raw(seq,(unsigned)strlen(seq));
    else if(c)term_send_raw(&c,1);
    window_damage(TERM);
}
static void draw_term(window_t *w){
    term_sync_size();
    int x=w->x+1,y=w->y+TITLE_BAR_HEIGHT+1,ww=w->w-2,hh=w->h-TITLE_BAR_HEIGHT-2;
    rect(x,y,ww,hh,BGTERM);
    damage_t old=clip;clip=intersect(clip,(damage_t){x,y,x+ww,y+hh});
    int cols=term.cols,rows=term.rows;
    for(int r=0;r<rows;r++){
        int width=0;struct vt_cell *line=vt_view_line(&term,r,&width);
        int py=y+r*17;
        if(!line){continue;}
        for(int c=0;c<cols&&c<width;c++){
            struct vt_cell cell=line[c];
            uint32_t fg=cell.fg,bg=cell.bg;
            if(cell.attr&VT_REVERSE){uint32_t t=fg;fg=bg;bg=t;}
            if(cell.attr&VT_DIM&&fg!=VT_DEF_FG){fg=cell.bg;}
            int px=x+8+c*8;
            if(bg!=VT_DEF_BG)rect(px,py,8,17,bg);
            if(cell.ch!= ' '&&cell.ch!=0)glyph_cp(px,py,cell.ch,fg,1);
            if(cell.attr&VT_UNDERLINE)rect(px,py+15,8,1,fg);
        }
    }
    if(term.view_offset==0&&term.cursor_visible&&term_child>=0){
        int cx=x+8+clamp(term.cx,0,cols-1)*8,cy=y+clamp(term.cy,0,rows-1)*17;
        rect(cx,cy+1,focused_window==TERM?2:1,15,focused_window==TERM?TGREEN:0xff6d8a9e);
    }
    if(term.scroll_count>(unsigned)rows){
        int track=hh-4,thumb=(int)((uint64_t)track*rows/(term.scroll_count+(unsigned)rows));if(thumb<14)thumb=14;
        if(thumb>track)thumb=track;
        int max=(int)term.scroll_count,span=track-thumb;
        int up=max?(int)((int64_t)span*term.view_offset/max):0;
        int ty=y+2+(span-up);
        roundrect(x+ww-6,ty,4,thumb,2,0xff4e6b82,255);
    }
    clip=old;
}
/* Real kernel counters; 0.16.0 does not export CPU utilization. */
static struct {long free,blocks,blocksize,freeblocks,hits,misses,states[32];unsigned tasks;} mon;
static void monitor_refresh(void){mon.free=desktop_native(48,0,0,0);mon.blocks=desktop_native(49,3,0,0);mon.blocksize=desktop_native(49,2,0,0);mon.freeblocks=desktop_native(49,7,0,0);mon.hits=desktop_native(49,4,0,0);mon.misses=desktop_native(49,5,0,0);mon.tasks=0;for(unsigned i=0;i<32;i++){mon.states[i]=desktop_native(47,i,0,0);if(mon.states[i]>0)mon.tasks++;}window_damage(MONITOR);}
static void draw_monitor(window_t *w){int x=w->x+12,y=w->y+TITLE_BAR_HEIGHT+12;char s[80];text(x,y,"LIVE KERNEL COUNTERS",MUTED,0);vibe_snprintf(s,sizeof(s),"VM pool free: %u MiB",mon.free>0?(unsigned)((uint64_t)mon.free>>20):0);text(x,y+22,s,INK,0);vibe_snprintf(s,sizeof(s),"Disk free: %u KiB",mon.freeblocks>0&&mon.blocksize>0?(unsigned)(((uint64_t)mon.freeblocks*(uint64_t)mon.blocksize)>>10):0);text(x,y+42,s,INK,0);if(mon.blocks>0&&mon.freeblocks>=0){int width=w->w-26;roundrect(x,y+63,width,7,3,C(0xe0e8f0),255);int freew=(int)((uint64_t)width*(uint64_t)mon.freeblocks/(uint64_t)mon.blocks);roundrect(x,y+63,clamp(freew,0,width),7,3,C(0x369c83),255);}vibe_snprintf(s,sizeof(s),"Cache: %u hits / %u misses",mon.hits>0?(unsigned)mon.hits:0,mon.misses>0?(unsigned)mon.misses:0);text(x,y+79,s,MUTED,0);vibe_snprintf(s,sizeof(s),"Non-free TIDs: %u   |   raw states",mon.tasks);text(x,y+102,s,INK,0);int j=0;for(unsigned i=0;i<32&&y+126+j*18<w->y+w->h-17;i++)if(mon.states[i]>0){vibe_snprintf(s,sizeof(s),"TID %u      STATE %d",i+1,(int)mon.states[i]);text(x,y+123+j*18,s,MUTED,1);j++;}}

#define DOCK_Y (BOTTOM+4)
#define TRAY_X (SCREEN_WIDTH-160)
#include "network_ui.h"
static int menu_item(int);
static int dock_hit(int,int);
static int launcher_hit(int,int);
static void menu_damage(void);
static void menu_toggle(void);
#include "modern_ui.h"
#include "video_ui.h"

/* Window decorations and z order from the original compositor's design.
 * Native callbacks render into the same clipped tile; no kapi pointers. */
#include "calc_client.h"
#include "store_ui.h"
static void close_window(int);
#include "browser_ui.h"
static void draw_window(int i){window_t *w=&windows[i];if(!w->active||w->minimized||!intersects_clip(w->x-8,w->y-8,w->w+16,w->h+20))return;int x=w->x,y=w->y,ww=w->w,hh=w->h,focus=focused_window==i;shadow(x,y,ww,hh);roundrect(x,y,ww,hh,5,LINE,255);roundrect(x+1,y+1,ww-2,hh-2,4,WHITE,255);roundrect(x+1,y+1,ww-2,TITLE_BAR_HEIGHT+3,4,dark_theme?(focus?C(0x30363d):C(0x252a30)):(focus?C(0xe8edf2):C(0xdce3e9)),255);rect(x+1,y+TITLE_BAR_HEIGHT,ww-2,hh-TITLE_BAR_HEIGHT-2,WHITE);rect(x+1,y+TITLE_BAR_HEIGHT,ww-2,1,LINE);roundrect(x+8,y+7,18,18,4,iconcolors[i],255);text(x+37,y+7,titles[i],focus?INK:MUTED,0);int bx=x+ww-82;line(bx+8,y+18,bx+19,y+18,INK);bx+=26;rect(bx+8,y+11,11,1,INK);rect(bx+8,y+20,11,1,INK);rect(bx+8,y+11,1,10,INK);rect(bx+18,y+11,1,10,INK);bx+=26;line(bx+8,y+11,bx+18,y+21,INK);line(bx+18,y+11,bx+8,y+21,INK);if(i==NOTES&&doc.modified)circle(x+ww-94,y+16,3,BLUE);damage_t old=clip;clip=intersect(old,(damage_t){x+1,y+TITLE_BAR_HEIGHT+1,x+ww-1,y+hh-2});switch(i){case NOTES:draw_note(w);break;case FILES:draw_modern_files(w);break;case TERM:draw_term(w);break;case MONITOR:draw_monitor(w);break;case NETWORK:draw_network(w);break;case SETTINGS:draw_settings(w);break;case CALC:draw_calc(w);break;case STORE:draw_store(w);break;case PLAYER:draw_player(w);break;case BROWSER:draw_browser(w);break;}clip=old;for(int k=0;k<3;k++)rect(x+ww-5-k*3,y+hh-5,2,2,C(0xa5b7c8));for(int k=0;k<2;k++)rect(x+ww-5-k*3,y+hh-8,2,2,C(0xa5b7c8));}
#define DOCK_X 56
#define DOCK_W (MAX_WINDOWS*DOCK_STEP+12)
#define DOCK_STEP 46
#define MENU_X 8
#define MENU_W 440
#include "tray_ui.h"
static int menu_row_h(void){return BOTTOM-4>=544?42:31;}
static int menu_height(void){return menu_row_h()==42?544:419;}
static int menu_y(void){int y=BOTTOM-menu_height()-4;return y<4?4:y;}
#define MENU_Y (menu_y())
#define MENU_H (menu_height())
static void menu_damage(void){add_damage(MENU_X-9,menu_y()-9,MENU_W+18,menu_height()+20);}
static int st_menu_match(const char *s,const char *q){for(;*s||!*q;s++){unsigned i=0;while(q[i]&&s[i]){char a=s[i],b=q[i];if(a>='A'&&a<='Z')a+=32;if(b>='A'&&b<='Z')b+=32;if(a!=b)break;i++;}if(!q[i])return 1;if(!*s)break;}return 0;}
static char menu_query[32];
static void menu_toggle(void){path_cancel();menu_damage();menu_open=!menu_open;if(menu_open){tray_close();menu_query[0]=0;store_refresh();if(notices_open){notices_open=0;request_redraw();}}dock_damage();}
/* The taskbar shows only pinned or running applications, in two groups. */
static int dock_visible(int i){return (pinned_mask&(1u<<i))||windows[i].active;}
static int dock_running(void){int n=0;for(int i=0;i<MAX_WINDOWS;i++)if(windows[i].active&&!(pinned_mask&(1u<<i)))n++;return n;}
static int dock_stride(void){
 int pins=0,running=0;for(int i=0;i<MAX_WINDOWS;i++)if(dock_visible(i)){if(pinned_mask&(1u<<i))pins++;else running++;}
 int n=pins+running;if(n<=1)return DOCK_STEP;
 int gap=pins&&running?10:0;
 int avail=(TRAY_X-60)-DOCK_X-4-gap;
 int step=avail/n;if(step>DOCK_STEP)step=DOCK_STEP;if(step<31)step=31;
 return step;
}
static int dock_x(int i){if(!dock_visible(i))return -1;int step=dock_stride(),x=DOCK_X;unsigned pins=0;for(int j=0;j<MAX_WINDOWS;j++)if(pinned_mask&(1u<<j)){if(j==i)return x;x+=step;pins++;}if(pins)x+=10;for(int j=0;j<MAX_WINDOWS;j++)if(windows[j].active&&!(pinned_mask&(1u<<j))){if(j==i)return x;x+=step;}return -1;}
static int dock_hit(int xx,int yy){int step=dock_stride();for(int i=0;i<MAX_WINDOWS;i++){int x=dock_x(i);if(x>=0&&inside(xx,yy,x,DOCK_Y,step-3,40))return i;}return -1;}
static int menu_matches(int i){return st_menu_match(titles[i],menu_query)||st_menu_match(labels[i],menu_query);}
static int menu_item(int row){if(*menu_query)for(unsigned j=0;j<store_count;j++)if(st_menu_match(store_entries[j].name,menu_query)){if(!row--)return MAX_WINDOWS+(int)j;}for(int i=0;i<MAX_WINDOWS;i++)if(menu_matches(i)){if(!row--)return i;}return -1;}
static int launcher_pick(int xx,int yy){int rh=menu_row_h(),my0=menu_y();return menu_open&&inside(xx,yy,MENU_X+12,my0+47,MENU_W-24,MAX_WINDOWS*rh)?menu_item((yy-my0-47)/rh):-1;}
static int launcher_hit(int xx,int yy){int i=launcher_pick(xx,yy);return i>=MAX_WINDOWS?-1:i;}
static void menu_launch(int i){if(i<0)return;if(i<MAX_WINDOWS){menu_toggle();open_window(i);return;}unsigned j=(unsigned)(i-MAX_WINDOWS);if(j>=store_count)return;char name[24],version[16];cpstr(name,sizeof(name),store_entries[j].name);cpstr(version,sizeof(version),store_entries[j].version);menu_toggle();open_window(STORE);cpstr(store_name,sizeof(store_name),name);cpstr(store_version,sizeof(store_version),version);store_launch("run");}
static void draw_menu(void){if(!menu_open)return;int mh=menu_height(),my0=menu_y(),rh=menu_row_h();shadow(MENU_X,my0,MENU_W,mh);roundrect(MENU_X,my0,MENU_W,mh,6,LINE,255);roundrect(MENU_X+1,my0+1,MENU_W-2,mh-2,5,PAPER,255);int x=MENU_X+12,y=my0+12;text(x,y,"Applications",INK,0);roundrect(x+114,y-3,MENU_W-138,29,4,WHITE,255);clip_text(x+122,y+2,MENU_W-155,*menu_query?menu_query:"Search applications",*menu_query?INK:MUTED);rect(MENU_X+1,y+28,MENU_W-2,1,LINE);int ih=rh-3,isz=rh>=42?29:23;for(int row=0;row<MAX_WINDOWS;row++){int i=menu_item(row);if(i<0)break;int xx=MENU_X+12,yy=my0+47+row*rh;if(inside(mx,my,xx,yy,MENU_W-24,ih))roundrect(xx,yy,MENU_W-24,ih,4,SELECT,255);icon(i<MAX_WINDOWS?i:STORE,xx+5,yy+(ih-isz)/2,isz);text(xx+45,yy+(ih-UI_GH)/2,i<MAX_WINDOWS?titles[i]:store_entries[i-MAX_WINDOWS].name,INK,0);if(i<MAX_WINDOWS&&(pinned_mask&(1u<<i))){line(xx+MENU_W-62,yy+9,xx+MENU_W-52,yy+19,BLUE);line(xx+MENU_W-57,yy+14,xx+MENU_W-65,yy+22,BLUE);}}rect(MENU_X+1,my0+mh-64,MENU_W-2,1,LINE);button(x,my0+mh-49,128,"Restart",0);button(x+138,my0+mh-49,130,"Shut down",0);button(x+278,my0+mh-49,138,"Exit session",0);}
static void draw_notices(void){if(!notices_open)return;int x=SCREEN_WIDTH-470,y=BOTTOM-330;shadow(x,y,452,320);roundrect(x,y,452,320,7,PAPER,255);text(x+14,y+12,"Notifications",INK,0);button(x+344,y+8,92,"Clear",0);for(unsigned i=0;i<notice_count;i++){unsigned k=(notice_next+7-i)%8;int py=y+45+(int)i*32;rect(x+10,py,432,1,LINE);clip_text(x+15,py+7,420,notice_log[k],INK);}}
static void draw_dock(void){rect(0,BOTTOM,SCREEN_WIDTH,DOCK_HEIGHT,PAPER);rect(0,BOTTOM,SCREEN_WIDTH,1,LINE);roundrect(7,DOCK_Y,41,40,4,menu_open?SELECT:WHITE,255);line(18,DOCK_Y+11,29,DOCK_Y+20,BLUE);line(29,DOCK_Y+20,18,DOCK_Y+29,BLUE);line(24,DOCK_Y+11,35,DOCK_Y+20,BLUE);line(35,DOCK_Y+20,24,DOCK_Y+29,BLUE);int step=dock_stride(),pins=0,running=0;int isz=step>=44?30:26,barw=step>=44?29:23;for(int i=0;i<MAX_WINDOWS;i++){int x=dock_x(i);if(x<0)continue;if(pinned_mask&(1u<<i))pins++;else running++;int hot=inside(mx,my,x,DOCK_Y,step-3,40);roundrect(x,DOCK_Y,step-3,40,4,focused_window==i?SELECT:hot?LINE:PAPER,255);icon(i,x+(step-3-isz)/2,DOCK_Y+(40-isz)/2,isz);if(windows[i].active)rect(x+(step-3-barw)/2,DOCK_Y+36,barw,3,focused_window==i?BLUE:MUTED);}if(pins&&running)rect(DOCK_X+pins*step+3,DOCK_Y+6,1,28,LINE);int tx=TRAY_X;rect(tx-8,DOCK_Y+5,1,30,LINE);int nx=tx-55;roundrect(nx-5,DOCK_Y+3,40,34,4,notices_open?SELECT:PAPER,255);roundrect(nx+5,DOCK_Y+11,14,13,5,MUTED,255);rect(nx+2,DOCK_Y+24,20,2,MUTED);circle(nx+12,DOCK_Y+28,2,MUTED);if(notice_count)circle(nx+24,DOCK_Y+8,4,BLUE);roundrect(tx-4,DOCK_Y+3,34,34,4,tray_open==TRAY_NETWORK?SELECT:PAPER,255);if(wifi_ok&&wlan.state==VM_WIFI_CONNECTED){tray_signal(tx+2,DOCK_Y+12,wifi_signal_bars(wlan.rssi));}else{uint32_t c=wired_ok?INK:MUTED;rect(tx+2,DOCK_Y+10,23,2,c);rect(tx+2,DOCK_Y+10,2,15,c);rect(tx+23,DOCK_Y+10,2,15,c);rect(tx+2,DOCK_Y+23,23,2,c);rect(tx+12,DOCK_Y+25,3,5,c);rect(tx+7,DOCK_Y+29,13,2,c);if(wired_ok)circle(tx+24,DOCK_Y+28,3,C(0x46aa80));}roundrect(tx+35,DOCK_Y+3,45,34,4,tray_open==TRAY_SOUND?SELECT:PAPER,255);int sx=tx+43;tray_speaker(sx,DOCK_Y+11,muted||!volume,INK);text(tx+96,DOCK_Y+12,panel_clock,INK,0);}
/* Geometric wallpaper: a handful of opaque spans per scanline, no texture RAM. */
static void draw_background(void){if(wallpaper==2){uint32_t color=C(0x26394d);
#ifdef VM_PI_DESKTOP
uint32_t gpu=0;if(!desktop_native(VM_SYS_GPU_COLOR,(uintptr_t)&gpu,0,0))color=C(gpu&0xffffff);
#endif
rect(clip.x0,clip.y0,clip.x1-clip.x0,clip.y1-clip.y0,color);return;}for(int y=clip.y0;y<clip.y1;y++){uint32_t base=mix(wallpaper==0?C(0x1d254e):C(0x203e58),wallpaper==0?C(0xa281bb):C(0x81b7b2),(unsigned)y*255/(SCREEN_HEIGHT-1));rect(clip.x0,y,clip.x1-clip.x0,1,base);int a=SCREEN_WIDTH/5+y*3/4,b=SCREEN_WIDTH*3/4-y/3,c=SCREEN_WIDTH*7/8-y/2;rect(0,y,min_i(a,SCREEN_WIDTH),1,mix(base,wallpaper==0?C(0x3945a0):C(0x193d50),105));rect(a,y,max_i(0,b-a),1,mix(base,wallpaper==0?C(0xc0799b):C(0x3e8784),90));rect(c,y,SCREEN_WIDTH-c,1,mix(base,wallpaper==0?C(0x666ad8):C(0xa4ced0),85));int d=SCREEN_WIDTH/2+y/2;rect(d,y,max_i(0,SCREEN_WIDTH-d),1,mix(base,wallpaper==0?C(0x3949a1):C(0x579fa5),105));}}
static void draw_desktop(void){draw_background();for(int i=window_count-1;i>=0;i--)draw_window(window_order[i]);draw_dock();draw_menu();draw_notices();draw_tray();draw_context();draw_dialog();for(int y=0;y<16;y++)for(int x=0;x<16;x++){uint8_t v=cursor_bits[y*16+x];if(v)pixel(mx+x,my+y,v==1?C(0x152536):C(0xffffff));}}
/* Recompose a clipped dirty region, rather than holding an 8 MiB scene
 * in the 256 KiB user image. Tiles are packed to the dirty width, so narrow
 * updates fit more rows per bounded syscall. VirtIO copies each tile into its retained
 * scanout; present once per damage union. Old/new cursor regions included. */
static int paint_damage(damage_t r){r=intersect(r,screen_rect());if(!nonempty(r))return 0;tile_x=r.x0;tile_stride=r.x1-r.x0;int tile_rows=(int)(ARR(pixels)/(unsigned)tile_stride);for(int y=r.y0;y<r.y1;y+=tile_rows){tile_y=y;clip=(damage_t){r.x0,y,r.x1,min_i(y+tile_rows,r.y1)};draw_desktop();struct vm_display_blit b={(uint32_t)r.x0,(uint32_t)y,(uint32_t)(r.x1-r.x0),(uint32_t)(clip.y1-y),(uint32_t)tile_stride*4,0,(uintptr_t)pixels};int ok=0;for(unsigned t=0;t<3000;t++){if(!vibe_display_blit(&b)){ok=1;break;}if(vibe_errno!=11)break;vibe_nanosleep(1000000);}if(!ok)return -1;blits++;painted_pixels+=(uint64_t)b.width*b.height;}return 0;}
static int compose_damage(damage_t r){if(paint_damage(r))return -1;for(unsigned t=0;t<3000;t++){if(!vibe_display_present()){frames++;return 0;}if(vibe_errno!=11)break;vibe_nanosleep(1000000);}return -1;}
static int present_waiting;
/* Keep the retained scanout immutable until its transfer+flush fence retires.
 * Input, file jobs, audio and timers continue while a frame is in flight. */
static int render_service(void){
    if(!present_waiting){
        if(!nonempty(damage))return 0;
        if(display_soft_paced()){
            struct vm_time nowt;
            if(!vibe_clock_get(VM_CLOCK_MONOTONIC,&nowt)){
                uint64_t now=nowt.seconds*1000000000ull+nowt.nanoseconds;
                if(display_next_frame_ns&&now<display_next_frame_ns)return 0;
            }
        }
        damage_t r=damage;damage=(damage_t){0};if(paint_damage(r))return -1;present_waiting=1;
    }
    if(!vibe_display_present()){
        frames++;present_waiting=0;
        if(display_soft_paced()){
            struct vm_time nowt;
            if(!vibe_clock_get(VM_CLOCK_MONOTONIC,&nowt)){
                uint64_t now=nowt.seconds*1000000000ull+nowt.nanoseconds;
                display_next_frame_ns=now+1000000000ull/display_fps_values[display_fps_index];
            }
        }
        return 0;
    }
    return vibe_errno==11?0:-1;
}
static void choose_focus(void){focused_window=-1;for(int j=0;j<window_count;j++)if(windows[window_order[j]].active&&!windows[window_order[j]].minimized){focused_window=window_order[j];break;}}
static void window_default(int i,window_t *w){
    int active=w->active,minimized=w->minimized;
    *w=(window_t){0};
    w->active=active;w->minimized=minimized;
    switch(i){
    case NOTES:w->x=60;w->y=100;w->w=780;w->h=590;break;
    case FILES:w->x=850;w->y=88;w->w=990;w->h=650;break;
    case TERM:w->x=170;w->y=370;w->w=900;w->h=560;break;
    case MONITOR:w->x=1310;w->y=460;w->w=540;w->h=440;break;
    case NETWORK:w->x=1100;w->y=120;w->w=620;w->h=550;break;
    case SETTINGS:w->x=620;w->y=300;w->w=780;w->h=515;break;
    case CALC:w->x=940;w->y=220;w->w=408;w->h=310;break;
    case STORE:w->x=660;w->y=180;w->w=690;w->h=610;break;
    case PLAYER:w->x=460;w->y=180;w->w=820;w->h=560;break;
    case BROWSER:w->x=300;w->y=120;w->w=1282;w->h=755;break;
    }
}
static void fit_all_windows(int reset){
    int work= BOTTOM;
    int compact= SCREEN_WIDTH<1280||work<700;
    for(int i=0;i<MAX_WINDOWS;i++){
        window_t *w=&windows[i];
        int was_max=w->maximized;
        if(reset){
            int active=w->active,minimized=w->minimized;
            window_default(i,w);
            w->active=active;w->minimized=minimized;
            w->maximized=was_max;
        }
        if(!w->w||!w->h)continue;
        if(i==BROWSER){if(reset)w->maximized=0;browser_fit_window();continue;}
        int maxw=max_i(160,SCREEN_WIDTH-16),maxh=max_i(120,work-12);
        if(w->w>maxw)w->w=maxw;
        if(w->h>maxh)w->h=maxh;
        if(reset&&w->maximized){w->x=6;w->y=TOP+6;w->w=max_i(1,SCREEN_WIDTH-12);w->h=max_i(1,work-TOP-12);}
        else if(reset){
            if(compact){w->x=max_i(0,(SCREEN_WIDTH-w->w)/2);w->y=max_i(2,(work-w->h)/2);}
            else{w->x=clamp(w->x,4,max_i(4,SCREEN_WIDTH-w->w-4));w->y=clamp(w->y,4,max_i(4,work-w->h-4));}
        }else{
            w->x=clamp(w->x,3,max_i(3,SCREEN_WIDTH-w->w-3));
            w->y=clamp(w->y,TOP+2,max_i(TOP+2,work-w->h-1));
        }
    }
    if(windows[FILES].w)files_layout();
    if(windows[NOTES].w)note_dims();
    browser_fit_window();
}
static void open_window(int i){if(i!=FILES)path_cancel();window_t *w=&windows[i];if(!w->active){w->active=1;w->minimized=0;window_order[window_count++]=i;if(i==FILES){files_refresh();files_layout();}}w->minimized=0;bring_to_front(i);if(i==TERM)term_start();if(i==CALC)calc_start();if(i==STORE)store_refresh();if(i==MONITOR)monitor_refresh();if(i==SETTINGS)audio_available=desktop_native(VM_SYS_AUDIO_STATUS,0,0,0);if(i==NETWORK)wifi_status_refresh();if(i==BROWSER){browser_fit_window();browser_request_start();}window_damage(i);dock_damage();}
static void close_window(int i){window_t *w=&windows[i];if(i==CALC)calc_close();if(i==BROWSER)browser_stop();if(i==PLAYER)video_close();if(i==FILES)path_cancel();if(i==NETWORK){wifi_wipe();if(probe_handle>=0)probe_finish("Link test cancelled");}if(i==NOTES&&studio_child>=0){note_msg("Wait for build or run to finish.");return;}if(i==NOTES&&doc.modified&&!closing_note){closing_note=1;note_msg("Unsaved: save, or close again to discard.");return;}if(i==NOTES&&doc.modified){doc.modified=0;if(note_load(note_path)){note_free_data(&doc);note_init(&doc);note_safe=0;}}window_damage(i);for(int j=0;j<window_count;j++)if(window_order[j]==i){for(;j+1<window_count;j++)window_order[j]=window_order[j+1];window_count--;break;}w->active=w->minimized=0;if(focused_window==i)choose_focus();drag=resize=-1;selecting=0;dock_damage();request_redraw();}
static void minimize(int i){if(i==FILES)path_cancel();windows[i].minimized=1;if(focused_window==i)choose_focus();request_redraw();}
static void maximize(int i){window_t *w=&windows[i];window_damage(i);if(!w->maximized){w->restore_x=w->x;w->restore_y=w->y;w->restore_w=w->w;w->restore_h=w->h;w->x=6;w->y=TOP+6;w->w=SCREEN_WIDTH-12;w->h=BOTTOM-TOP-12;w->maximized=1;}else{w->x=w->restore_x;w->y=w->restore_y;w->w=w->restore_w;w->h=w->restore_h;w->maximized=0;}if(i==NOTES)note_dims();if(i==FILES)files_layout();window_damage(i);}
static void request_exit(void){if(studio_child>=0){notify("Wait for VibeStudio before exit");return;}if(store_child>=0){notify("Wait for VibeStore before exit");return;}if(file_job.active){notify("Finish or cancel transfer before exit");return;}wifi_wipe();if(probe_handle>=0)probe_finish("Link test cancelled");term_poll();if(doc.modified){open_window(NOTES);note_msg("Save or close unsaved document before exit.");return;}audio_stop();if(term_child>=0&&term_fd!=~0u){term_send_raw("exit\r",5);exit_pending=1;notify("Closing native shell...");return;}quit=1;}
static void gui_power(unsigned mode){if(doc.modified||file_job.active||store_child>=0||studio_child>=0){notify("Save notes and finish/cancel transfers before power off");return;}audio_stop();long rc=desktop_native(VM_SYS_POWER,mode,VM_POWER_CONFIRM,0);char m[80];vibe_snprintf(m,sizeof(m),"Power control refused (%ld)",rc);notify(m);}
static void mouse_down(void){if(dialog){dialog_click();return;}if(context_click())return;if(tray_click())return;if(inside(mx,my,TRAY_X-60,DOCK_Y,40,40)){notices_open=!notices_open;if(menu_open)menu_toggle();request_redraw();return;}if(notices_open){int x=SCREEN_WIDTH-470,y=BOTTOM-330;if(inside(mx,my,x+344,y+8,92,24)){notice_count=0;request_redraw();return;}if(inside(mx,my,x,y,452,320))return;notices_open=0;request_redraw();}if(inside(mx,my,7,DOCK_Y,41,40)){menu_toggle();return;}if(menu_open){int my0=menu_y(),mh=menu_height();int hit=launcher_pick(mx,my);int restart=inside(mx,my,MENU_X+12,my0+mh-49,128,24),off=inside(mx,my,MENU_X+150,my0+mh-49,130,24),exit_hit=inside(mx,my,MENU_X+290,my0+mh-49,138,24);if(hit>=0){menu_launch(hit);return;}if(restart||off){menu_toggle();power_mode=restart?VM_POWER_REBOOT:VM_POWER_OFF;dialog=D_POWER;request_redraw();return;}if(exit_hit){menu_toggle();request_exit();return;}if(inside(mx,my,MENU_X,my0,MENU_W,mh))return;menu_toggle();}int j=dock_hit(mx,my);if(j>=0){if(windows[j].active&&!windows[j].minimized&&focused_window==j)minimize(j);else open_window(j);return;}if(my>=BOTTOM)return;int i=window_at_point(mx,my);if(i<0){path_cancel();return;}if(i!=FILES)path_cancel();bring_to_front(i);window_t *w=&windows[i];int x=mx-w->x,y=my-w->y;if(y<TITLE_BAR_HEIGHT){if(x>=w->w-30){close_window(i);return;}if(x>=w->w-56){maximize(i);return;}if(x>=w->w-82){minimize(i);return;}if(!w->maximized){drag=i;dx=x;dy=y;}return;}if(!w->maximized&&x>=w->w-13&&y>=w->h-13){resize=i;dx=w->w-x;dy=w->h-y;return;}if(i==NETWORK){network_click(w,mx,my);return;}if(i==SETTINGS){settings_click(w);return;}if(i==CALC){calc_click(w);return;}if(i==STORE){store_click(w);return;}if(i==PLAYER){player_click(w);return;}if(i==BROWSER){browser_mouse_down(w);return;}if(i==NOTES){int base=TITLE_BAR_HEIGHT+1;if(y>=base+6&&y<base+30&&x>=9&&x<81){note_save();return;}if(y>=base+6&&y<base+30){if(x>=90&&x<166){studio_new();return;}if(x>=172&&x<248){studio_build();return;}if(x>=254&&x<330){studio_run();return;}if(x>=336&&x<454){studio_build_mode(1);return;}if(w->w>=570&&x>=461&&x<561){studio_project();return;}}if(y>=base+56&&my<w->y+w->h-25){unsigned row=doc.top+(unsigned)max_i(0,(y-base-56)/17),col=doc.left+(unsigned)max_i(0,(x-45)/8);note_move(&doc,note_at(&doc,row,col),keys.shift!=0);selecting=1;window_damage(i);}}else if(i==FILES){modern_files_click(w);}}
static void mouse_move(int xx,int yy){int ox=mx,oy=my;mx=clamp(xx,0,SCREEN_WIDTH-1);my=clamp(yy,0,SCREEN_HEIGHT-1);if(ox==mx&&oy==my)return;if(tray_open&&(tray_inside(ox,oy)||tray_inside(mx,my)))tray_damage();if(pressed&&tray_volume_drag){tray_drag_volume();add_damage(ox,oy,16,16);add_damage(mx,my,16,16);return;}file_drag_move();if(ctx_count)ctx_damage();add_damage(ox,oy,16,16);add_damage(mx,my,16,16);if(oy>=BOTTOM||my>=BOTTOM)dock_damage();window_t *fw=&windows[FILES];if(fw->active&&!fw->minimized&&(inside(ox,oy,fw->x+1,fw->y+TITLE_BAR_HEIGHT+1,fw->w-2,FILE_TOOL_H)||inside(mx,my,fw->x+1,fw->y+TITLE_BAR_HEIGHT+1,fw->w-2,FILE_TOOL_H)))add_damage(fw->x+1,fw->y+TITLE_BAR_HEIGHT+1,fw->w-2,FILE_TOOL_H);if(menu_open&&(inside(ox,oy,MENU_X,menu_y(),MENU_W,menu_height())||inside(mx,my,MENU_X,menu_y(),MENU_W,menu_height())))menu_damage();if(pressed&&drag>=0){window_t *w=&windows[drag];window_damage(drag);w->x=clamp(mx-dx,3,SCREEN_WIDTH-w->w-3);w->y=clamp(my-dy,TOP+2,BOTTOM-w->h);window_damage(drag);}else if(pressed&&resize>=0){window_t *w=&windows[resize];window_damage(resize);int maxw=max_i(1,SCREEN_WIDTH-w->x-3),maxh=max_i(1,BOTTOM-w->y);int minw=resize==NETWORK?460:resize==FILES?700:resize==SETTINGS?630:resize==PLAYER?390:MINW;int minh=resize==NETWORK?490:resize==FILES?390:resize==SETTINGS?460:resize==PLAYER?260:MINH;if(minw>maxw)minw=maxw;if(minh>maxh)minh=maxh;if(minw<1)minw=1;if(minh<1)minh=1;w->w=clamp(mx-w->x+dx,minw,maxw);w->h=clamp(my-w->y+dy,minh,maxh);if(resize==NOTES)note_dims();if(resize==FILES)files_layout();else if(resize==BROWSER)browser_fit_window();window_damage(resize);}else if(pressed&&selecting){window_t *w=&windows[NOTES];unsigned row=doc.top+(unsigned)max_i(0,(my-w->y-TITLE_BAR_HEIGHT-57)/17),col=doc.left+(unsigned)max_i(0,(mx-w->x-45)/8);note_move(&doc,note_at(&doc,row,col),1);window_damage(NOTES);}browser_hover(mx,my);}
static void handle_key(unsigned code,int value){unsigned *flag=0,bit=0;switch(code){case 42:flag=&keys.shift;bit=1;break;case 54:flag=&keys.shift;bit=2;break;case 29:flag=&keys.ctrl;bit=1;break;case 97:flag=&keys.ctrl;bit=2;break;case 56:flag=&keys.alt;bit=1;break;case 100:flag=&keys.alt;bit=2;break;default:break;}if(flag){if(value)*flag|=bit;else *flag&=~bit;if(focused_window==BROWSER&&windows[BROWSER].active&&!windows[BROWSER].minimized&&!dialog&&!menu_open&&!ctx_count&&!tray_open)browser_key(code,value);return;}
#ifdef VM_PI_DESKTOP
    if (value == 1 && keys.ctrl && keys.alt && code == 59) {
        request_exit();
        return;
    }
#endif
    if(code==58){if(value==1)keys.caps^=1;if(focused_window==BROWSER&&windows[BROWSER].active&&!windows[BROWSER].minimized&&!dialog&&!menu_open&&!ctx_count&&!tray_open)browser_key(code,value);return;}if(value!=1&&value!=2)return;if(dialog){dialog_key(code);return;}if(ctx_count){if(code==1)ctx_close();return;}if(tray_open){if(code==1)tray_close();else if((code==125||code==126)&&value==1){tray_close();menu_toggle();}else if(tray_open==TRAY_SOUND&&!keys.ctrl&&!keys.alt){if(code==103||code==108)tray_set_volume(volume+(code==103?5:-5));else if(code==57&&tray_has_media()){player_toggle();tray_damage();}}return;}if(focused_window==FILES&&path_editing&&!menu_open){path_key(code);return;}if(code==1&&value==1){if(menu_open)menu_toggle();else if(notices_open){notices_open=0;request_redraw();}else if(!(focused_window==BROWSER&&windows[BROWSER].active&&!windows[BROWSER].minimized))return;}if((code==125||code==126)&&value==1){menu_toggle();return;}if(menu_open){if(code==28||code==96){int i=menu_item(0);if(i>=0)menu_launch(i);return;}unsigned n=(unsigned)strlen(menu_query);if(code==14&&n)menu_query[n-1]=0;else if(!keys.ctrl&&!keys.alt&&n+1<sizeof(menu_query)){char c=note_ascii(code,keys.shift,keys.caps);if(c>=32&&c<=126){menu_query[n]=c;menu_query[n+1]=0;}}menu_damage();return;}if(keys.alt&&code==15&&value==1){for(int i=0;i<MAX_WINDOWS;i++){int j=(focused_window+1+i)%MAX_WINDOWS;if(windows[j].active&&!windows[j].minimized){bring_to_front(j);break;}}return;}if(code>=59&&code<=64&&keys.ctrl&&value==1){open_window((int)code-59);return;}if(focused_window==BROWSER&&windows[BROWSER].active&&!windows[BROWSER].minimized){browser_key(code,value);return;}if(focused_window==NETWORK){network_key(code);return;}if(focused_window==STORE){store_key(code);return;}if(focused_window==PLAYER){player_key(code);return;}if(focused_window==CALC){if(code==28||code==96)calc_send('=');else if(code==14)calc_send('C');else{char c=note_ascii(code,keys.shift,keys.caps);if(c&&strchr("0123456789+-*/=cC",c))calc_send((unsigned)c);}return;}if(focused_window==NOTES){int a=(studio_makefile()&&value&&code==15&&!keys.ctrl)?note_insert(&doc,"\t",1):note_key(&doc,&keys,code,value);if(a==NOTE_SAVE)note_save();else if(a==NOTE_QUIT)close_window(NOTES);else if(a==NOTE_DRAW){closing_note=0;if(doc.modified)note_msg("Modified - Ctrl+S saves.");window_damage(NOTES);}else if(a==NOTE_FULL)note_msg("Document limit reached (4 MiB).");}else if(focused_window==FILES){modern_files_key(code);}else if(focused_window==TERM){term_key(code,value);}}
static void handle_input(const struct vm_input_event *e){if(exit_pending)return;if(e->type==VM_EV_REL){if(e->code==0)mouse_move(mx+clamp(e->value,-SCREEN_WIDTH,SCREEN_WIDTH),my);else if(e->code==1)mouse_move(mx,my+clamp(e->value,-SCREEN_HEIGHT,SCREEN_HEIGHT));else if(e->code==8&&focused_window==BROWSER&&windows[BROWSER].active&&!windows[BROWSER].minimized&&!dialog&&!ctx_count&&!menu_open&&browser_client(mx,my,&windows[BROWSER]))browser_scroll(e->value);else if(e->code==8&&tray_scroll(e->value)){}else if(e->code==8&&focused_window==NETWORK&&wifi_ok){if(e->value>0&&wifi_top)wifi_top--;if(e->value<0&&wifi_top+4<scan.count)wifi_top++;window_damage(NETWORK);}else if(e->code==8&&focused_window==FILES){if(!dialog&&!ctx_count&&files_wheel_target())files_scroll(e->value);}else if(e->code==8&&focused_window==TERM){term_scroll(e->value>0?3*e->value:-3*-e->value);}}else if(e->type==VM_EV_KEY){if(e->code==272){if(e->value==1&&!pressed){pressed=1;mouse_down();}else if(e->value==0){browser_mouse_up();file_drag_end();tray_volume_drag=0;pressed=0;drag=resize=-1;selecting=0;}}else if(e->code==273){if(e->value==1&&!pressed){int hit=tray_icon_hit(mx,my);if(hit)tray_toggle(hit);else if(tray_inside(mx,my)){}else{tray_close();ctx_show();}}}else if(e->code<256)handle_key(e->code,e->value);}}
static void refresh_clock(void){struct vm_time t={0};if(!vibe_clock_get(VM_CLOCK_REALTIME,&t)){char s[16];unsigned m=(unsigned)((t.seconds/60)%1440);vibe_snprintf(s,sizeof(s),"%02u:%02u",m/60,m%60);if(strcmp(s,panel_clock)){cpstr(panel_clock,sizeof(panel_clock),s);dock_damage();}}}
static int desktop_display_refresh(void){
    struct vm_display_info d;
    if(vibe_display_close())return -1;
    int r=-1;
    for(unsigned i=0;i<300;i++){r=vibe_display_open(&d);if(!r||vibe_errno!=11)break;vibe_nanosleep(10000000);}
    if(r)return -1;
    if(d.format!=VM_PIX_XRGB8888||d.width<320||d.height<240||
       d.width>SCREEN_WIDTH_MAX||d.height>SCREEN_HEIGHT_MAX||d.stride!=d.width*4)return -1;
    if((int)d.width!=screen_width||(int)d.height!=screen_height){
        screen_width=(int)d.width;screen_height=(int)d.height;
        if(mx>=screen_width)mx=screen_width-1;
        if(my>=screen_height)my=screen_height-1;
        pressed=selecting=tray_volume_drag=0;drag=resize=-1;selecting=0;file_drag_candidate=file_dragging=0;
        ctx_close();
        fit_all_windows(1);
    }
    present_waiting=0;
    request_redraw();
    return 0;
}
static void init_desktop(void){settings_load();for(int i=0;i<MAX_WINDOWS;i++){window_default(i,&windows[i]);windows[i].active=windows[i].minimized=0;}mx=screen_width/2;my=screen_height/2;pins_load();refresh_clock();display_apply(0);fit_all_windows(1);wifi_status_refresh();note_dims();if(note_load(note_path)){note_safe=0;}request_redraw();}
/* Actual guest smoke path, invoked only by the automated QEMU test. */
static int video_smoke(void){open_window(PLAYER);video_open("/etc/demo.y4m");if(!video_ready||video_count!=24){vibe_printf("[VIDEO] FAIL open sample: %s\n",video_message);video_close();vibe_display_close();return 1;}uint32_t first=0,second=0;for(unsigned i=0;i<video.bytes;i++)first=first*33u+video_frame[i];if(compose_damage(screen_rect())){video_close();vibe_display_close();return 1;}video_due=player_now();video_tick();if(!video_ready||!video_index){video_close();vibe_display_close();return 1;}for(unsigned i=0;i<video.bytes;i++)second=second*33u+video_frame[i];if(first==second||compose_damage(screen_rect())){video_close();vibe_display_close();return 1;}unsigned n=video_count;video_close();if(vibe_display_close())return 1;vibe_printf("[VIDEO] PASS native Y4M file, %u frames, timer advance, GPU presentation and cleanup\n",n);return 0;}
int main(int argc,char **argv,char **env){(void)env;int once=argc>1&&!strcmp(argv[1],"--once");struct vm_display_info d;int r=-1;for(unsigned i=0;i<300;i++){r=vibe_display_open(&d);if(!r||vibe_errno!=11)break;vibe_nanosleep(10000000);}if(r){vibe_printf("[DESKTOP] Cannot open GPU: %d\n",vibe_errno);return 1;}if(d.format!=VM_PIX_XRGB8888||d.width<320||d.height<240||d.width>SCREEN_WIDTH_MAX||d.height>SCREEN_HEIGHT_MAX||d.stride!=d.width*4){vibe_display_close();vibe_printf("[DESKTOP] Unsupported mode\n");return 1;}screen_width=(int)d.width;screen_height=(int)d.height;struct vm_input_info input={0};if(vibe_input_info(&input)){vibe_display_close();return 1;}unsigned dropped=input.dropped;init_desktop();vibe_printf("[DESKTOP] Native desktop %ux%u ready; input devices=%u\n",SCREEN_WIDTH,SCREEN_HEIGHT,input.devices);if(argc>1&&!strcmp(argv[1],"--video-smoke"))return video_smoke();unsigned tick=0;struct vm_time mt={0};vibe_clock_get(VM_CLOCK_MONOTONIC,&mt);uint64_t monitor_at=mt.seconds*1000000000ull+mt.nanoseconds+1000000000ull;while(!quit){if(once&&nonempty(damage)){damage_t rgn=damage;damage=(damage_t){0};if(compose_damage(rgn))return 1;break;}if(render_service()){vibe_printf("[DESKTOP] GPU present failed errno=%d\n",vibe_errno);break;}struct vm_input_event e;for(unsigned i=0;i<256&&!vibe_input_read(&e);i++){handle_input(&e);if(quit)break;}term_poll();if(exit_pending&&term_child<0)quit=1;studio_poll();calc_poll();store_poll();browser_poll();probe_poll();dhcp_ui_poll();audio_tick();video_tick();tray_poll();file_job_tick();if(++tick>=16){tick=0;refresh_clock();if(!vibe_input_info(&input)&&input.dropped!=dropped){dropped=input.dropped;keys.shift=keys.ctrl=keys.alt=0;pressed=selecting=tray_volume_drag=0;file_drag_candidate=file_dragging=0;drag=resize=-1;notify("Input overflow - retry");}}if(windows[MONITOR].active&&!windows[MONITOR].minimized&&drag<0&&resize<0&&!vibe_clock_get(VM_CLOCK_MONOTONIC,&mt)){uint64_t now=mt.seconds*1000000000ull+mt.nanoseconds;if(now>=monitor_at){monitor_refresh();refresh_clock();monitor_at=now+1000000000ull;}}if((!nonempty(damage)||present_waiting||display_soft_paced())&&!quit)vibe_nanosleep(4000000);}if(term_child>=0){if(term_fd!=~0u)term_send_raw("\x03exit\r",6);for(unsigned t=0;t<100&&term_child>=0;t++){term_poll();vibe_nanosleep(10000000);}if(term_child>=0){desktop_native(VM_SYS_KILL_CHILD,(uint64_t)term_child,0,0);vibe_wait(term_child);term_child=-1;}if(term_fd!=~0u){vibe_close(term_fd);term_fd=~0u;}}calc_close();for(unsigned t=0;t<100&&calc_child>=0;t++){calc_poll();vibe_nanosleep(10000000);}if(calc_child>=0){desktop_native(VM_SYS_KILL_CHILD,(uint64_t)calc_child,0,0);vibe_wait(calc_child);vibe_unmap(calc_surface,sizeof(*calc_surface));}browser_shutdown();video_close();audio_stop();wifi_wipe();if(probe_handle>=0)probe_finish("Link test cancelled");vibe_printf("[DESKTOP] frames=%u blits=%u pixels=%llu\n",frames,blits,(unsigned long long)painted_pixels);if(present_waiting){for(unsigned t=0;t<1000&&present_waiting;t++){if(render_service())break;vibe_nanosleep(1000000);}}if(vibe_display_close())return 1;return once||quit?0:1;}
