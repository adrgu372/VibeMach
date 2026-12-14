/* VibeDesktop native port, VibeMach 0.16.0. No Linux ABI in guest.
 * Damage union, clipping, front-to-back window ordering and cursor bitmap
 * adapted from VibeOS/user/bin/desktop3.c supplied by the project owner.
 * The original direct-framebuffer backend is replaced by bounded GPU tiles.
 */
#include "vibe/libc.h"
#include "vibe/ui.h"
#include "note_model.h"
#include "glyphs.h"
#define SCREEN_WIDTH 1920
#define SCREEN_HEIGHT 1080
#define TILE 8
_Static_assert(SCREEN_WIDTH*TILE*4<=65536,"bounded blit");
#define TITLE_BAR_HEIGHT 32
#define DOCK_HEIGHT 48
#define TOP 0
#define BOTTOM (SCREEN_HEIGHT-DOCK_HEIGHT)
#define MAX_WINDOWS 5
#define NOTES 0
#define FILES 1
#define TERM 2
#define MONITOR 3
#define NETWORK 4
#define C(c) (0xff000000u|(c))
#define INK C(0x24364b)
#define MUTED C(0x63778c)
#define BLUE C(0x2479db)
#define WHITE C(0xffffff)
#define PAPER C(0xf7f9fc)
#define LINE C(0xdce5ee)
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
static int mx=SCREEN_WIDTH/2,my=SCREEN_HEIGHT/2,drag=-1,resize=-1,dx,dy,pressed,selecting;
static int quit,closing_note,exit_pending,menu_open;
static char panel_clock[16]="--:--";
static struct note_keys keys;
static const char *titles[MAX_WINDOWS]={"VibeNote","VibeFiles","VibeTerm","VibeMonitor","Network Manager"};
static const char *labels[MAX_WINDOWS]={"Notes","Files","Terminal","Monitor","Network"};
static const uint32_t iconcolors[MAX_WINDOWS]={C(0xe4a53d),C(0x3784df),C(0x294158),C(0x369c83),C(0x3999c6)};
static char notice[96]="Ready";
static void request_redraw(void);
#include "compositor_core.h"
static void request_redraw(void){add_damage(0,0,SCREEN_WIDTH,SCREEN_HEIGHT);}
static void window_damage(int i){if(i>=0&&i<MAX_WINDOWS){window_t *w=&windows[i];add_damage(w->x-8,w->y-8,w->w+16,w->h+20);}}
static void dock_damage(void){add_damage(0,BOTTOM,SCREEN_WIDTH,SCREEN_HEIGHT-BOTTOM);}
static void notify(const char *s){vibe_snprintf(notice,sizeof(notice),"%s",s);dock_damage();}
static uint32_t pixels[SCREEN_WIDTH*TILE];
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
static void center(int x,int y,int w,const char *s,uint32_t c){text(x+(w-textwidth(s,0))/2,y,s,c,0);}
static void button(int x,int y,int w,const char *s,int primary){roundrect(x,y,w,24,5,primary?BLUE:C(0xe8eff6),255);center(x,y+3,w,s,primary?WHITE:INK);}
static void icon(int i,int x,int y,int s){roundrect(x,y,s,s,9,iconcolors[i],255);int a=x+8,b=y+8,w=s-16;switch(i){case NOTES:roundrect(a,b,w,w,3,WHITE,255);for(int k=0;k<3;k++)rect(a+3,b+5+5*k,w-6,1,C(0xb18a3d));break;case FILES:roundrect(a,b+3,w,w-3,3,C(0xcfe8ff),255);roundrect(a,b,w/2,8,2,C(0xe7f4ff),255);break;case TERM:roundrect(a,b,w,w,3,C(0x102234),255);line(a+3,b+5,a+7,b+9,TGREEN);line(a+7,b+9,a+3,b+13,TGREEN);rect(a+10,b+13,8,2,TGREEN);break;case MONITOR:for(int k=0;k<3;k++)rect(a+k*7,b+w-(k+1)*5,4,(k+1)*5,WHITE);break;case NETWORK:for(int k=0;k<4;k++)rect(a+k*5,b+w-(k+1)*4,3,(k+1)*4,WHITE);break;}}

/* Document model from VibeNote 0.1. No framebuffer ownership in the client. */
static struct note doc;
static char note_path[64]="/disk/notepad.txt",note_status[96]="Ready";
static int note_exists,note_safe=1;static uint64_t note_inode;
static void note_msg(const char *s){cpstr(note_status,sizeof(note_status),s);window_damage(NOTES);}
static void note_dims(void){window_t *w=&windows[NOTES];note_cols=(unsigned)max_i(1,(w->w-58)/8);note_rows=(unsigned)max_i(1,(w->h-114)/17);note_visible(&doc);}
static int note_load(const char *p){if(doc.modified){note_msg("Save changes before opening another file.");return -1;}struct vm_stat st;char buf[NOTE_MAX+1];unsigned n=0;int present=!vibe_lstat(p,&st);if(!present&&vibe_errno!=2){note_msg("Cannot inspect file.");return -1;}if(present){if((st.mode&0170000u)!=0100000u||st.size>NOTE_MAX){note_msg("Not a supported text file (max 8 KiB).");return -1;}long f=vibe_open(p,VM_O_READ);if(f<0){note_msg("Cannot open file.");return -1;}while(n<NOTE_MAX){long r=vibe_read((unsigned)f,buf+n,NOTE_MAX-n);if(r<0){vibe_close((unsigned)f);note_msg("Read failed.");return -1;}if(!r)break;n+=(unsigned)r;}if(n==NOTE_MAX){char c;long r=vibe_read((unsigned)f,&c,1);if(r){vibe_close((unsigned)f);note_msg("File too large or read failed.");return -1;}}if(vibe_close((unsigned)f)){note_msg("Close failed.");return -1;}for(unsigned j=0;j<n;j++){unsigned char c=(unsigned char)buf[j];if(c!='\n'&&c!='\t'&&(c<32||c>126)){note_msg("Only ASCII text supported.");return -1;}}}memset(&doc,0,sizeof(doc));if(n)memcpy(doc.data,buf,n);doc.len=n;doc.data[n]=0;note_exists=present;note_inode=present?st.inode:0;note_safe=1;cpstr(note_path,sizeof(note_path),p);closing_note=0;note_msg(present?"Opened from disk.":"New document - Ctrl+S to save.");return 0;}
static void note_save(void){if(!note_safe){note_msg("Open a valid document first.");return;}struct vm_stat st;int r=vibe_lstat(note_path,&st);if((r&&vibe_errno!=2)||(note_exists&&(r||(st.mode&0170000u)!=0100000u||st.inode!=note_inode))||(!note_exists&&!r)){note_msg("Target changed. Reopen before saving.");return;}long rc=desktop_native(note_exists?58:52,(uintptr_t)note_path,(uintptr_t)doc.data,doc.len);if(rc<0){vibe_snprintf(note_status,sizeof(note_status),"Save failed (%d).",(int)-rc);window_damage(NOTES);return;}note_exists=1;if(!vibe_lstat(note_path,&st))note_inode=st.inode;else note_safe=0;doc.modified=0;closing_note=0;vibe_snprintf(note_status,sizeof(note_status),"Saved %u bytes to EXT4.",doc.len);vibe_printf("[DESKTOP] NOTE SAVED %u bytes: %s\n",doc.len,note_path);window_damage(NOTES);}
static void draw_note(window_t *w){int x=w->x+1,y=w->y+TITLE_BAR_HEIGHT+1,b=w->y+w->h-25;rect(x,y,w->w-2,52,PAPER);button(x+9,y+6,72,"Save",1);text(x+92,y+9,"Ctrl+S",MUTED,0);text(x+10,y+32,note_path,MUTED,0);rect(x,y+51,w->w-2,1,LINE);rect(x,y+52,36,b-y-52,C(0xf0f4f8));rect(x+36,y+52,1,b-y-52,LINE);int tx=x+44,ty=y+56;damage_t old=clip;clip=intersect(clip,(damage_t){x,y+52,w->x+w->w-5,b});unsigned start=note_min(doc.pos,doc.mark),end=note_max(doc.pos,doc.mark);for(unsigned row=0;row<note_rows;row++){unsigned p=note_line(&doc,doc.top+row);if(p==doc.len&&doc.top+row>note_row(&doc,doc.len))break;char num[12];vibe_snprintf(num,sizeof(num),"%u",doc.top+row+1);text(x+5,ty+(int)row*17,num,MUTED,1);unsigned stop=note_end(&doc,p);for(unsigned col=0;col<note_cols;col++){unsigned off=p+doc.left+col;if(off>stop)break;int px=tx+(int)col*8,py=ty+(int)row*17;if(off>=start&&off<end)rect(px,py,8,17,C(0xc7e3ff));if(off<stop)glyph(px,py,(unsigned char)doc.data[off],INK,1);if(off==doc.pos&&focused_window==NOTES)rect(px,py+1,1,15,BLUE);}}clip=old;rect(x,b,w->w-2,24,PAPER);rect(x,b,w->w-2,1,LINE);text(x+8,b+3,note_status,doc.modified?C(0x9a651b):MUTED,0);}

/* Native file manager: directory enumeration, navigation and opening text. */
#define FILE_MAX 64
struct file_entry{char name[64];uint64_t size;unsigned mode;};
static struct file_entry files[FILE_MAX];
static unsigned file_count,file_sel,file_top;static char file_path[64]="/disk",file_status[96]="";
static long dir_read(unsigned f,char *p,unsigned n){return desktop_native(45,f,(uintptr_t)p,n);}
static int joinpath(char *out,const char *base,const char *name){unsigned a=(unsigned)strlen(base),b=(unsigned)strlen(name);if(!a||a+b+(a>1)>=64)return -1;memcpy(out,base,a);if(a>1)out[a++]='/';memcpy(out+a,name,b+1);return 0;}
static void files_refresh(void){long f=vibe_open(file_path,VM_O_READ);file_count=file_sel=file_top=0;if(f<0){cpstr(file_status,sizeof(file_status),"Cannot open directory.");window_damage(FILES);return;}char name[64],path[64];long n=0;while(file_count<FILE_MAX&&(n=dir_read((unsigned)f,name,sizeof(name)-1))>0){if(n>=64)break;name[n]=0;if(!strcmp(name,".")||!strcmp(name,"..")||joinpath(path,file_path,name))continue;struct file_entry *e=&files[file_count++];cpstr(e->name,sizeof(e->name),name);struct vm_stat st;if(vibe_stat(path,&st)){e->size=0;e->mode=0;}else{e->size=st.size;e->mode=st.mode;}}vibe_close((unsigned)f);if(n<0)vibe_snprintf(file_status,sizeof(file_status),"Read error %d",(int)n);else vibe_snprintf(file_status,sizeof(file_status),file_count==FILE_MAX?"%u entries (limit)":"%u items",file_count);window_damage(FILES);}
static unsigned file_rows(void){return (unsigned)max_i(1,(windows[FILES].h-123)/23);}
static void files_visible(void){if(file_sel<file_top)file_top=file_sel;if(file_sel>=file_top+file_rows())file_top=file_sel-file_rows()+1;}
static void files_up(void){if(!strcmp(file_path,"/"))return;unsigned n=(unsigned)strlen(file_path);while(n>1&&file_path[n-1]!='/')n--;file_path[n>1?n-1:1]=0;files_refresh();}
static void open_window(int);
static void files_open(void){if(file_sel>=file_count)return;char p[64];if(joinpath(p,file_path,files[file_sel].name))return;if((files[file_sel].mode&0170000u)==0040000u){cpstr(file_path,sizeof(file_path),p);files_refresh();return;}if(note_load(p)){open_window(NOTES);return;}open_window(NOTES);}
static void draw_files(window_t *w){int x=w->x+1,y=w->y+TITLE_BAR_HEIGHT+1,b=w->y+w->h-25;rect(x,y,w->w-2,41,PAPER);button(x+7,y+6,44,"Up",0);button(x+56,y+6,69,"Open",1);button(x+130,y+6,75,"Refresh",0);rect(x,y+40,w->w-2,1,LINE);text(x+10,y+44,file_path,MUTED,0);int ty=y+65;for(unsigned j=0;j<file_rows()&&file_top+j<file_count;j++){unsigned i=file_top+j;struct file_entry *e=&files[i];int py=ty+(int)j*23;if(py+22>b)break;rect(x+6,py,w->w-14,22,i==file_sel?C(0xdcecff):j%2?PAPER:WHITE);int dir=(e->mode&0170000u)==0040000u;if(dir){roundrect(x+13,py+6,15,11,2,C(0x4c9ce7),255);rect(x+13,py+4,7,3,C(0x4c9ce7));}else{roundrect(x+15,py+4,11,14,2,C(0xc4d2e0),255);rect(x+17,py+8,7,1,WHITE);}damage_t old=clip;clip=intersect(clip,(damage_t){x+34,py,x+w->w-78,py+22});text(x+34,py+2,e->name,INK,0);clip=old;char s[20];if(dir)cpstr(s,sizeof(s),"Folder");else if(e->size>=1048576)vibe_snprintf(s,sizeof(s),"%llu MiB",(unsigned long long)(e->size>>20));else if(e->size>=1024)vibe_snprintf(s,sizeof(s),"%u KiB",(unsigned)(e->size>>10));else vibe_snprintf(s,sizeof(s),"%u B",(unsigned)e->size);text(x+w->w-71,py+3,s,MUTED,0);}rect(x,b,w->w-2,24,PAPER);rect(x,b,w->w-2,1,LINE);text(x+9,b+3,file_status,MUTED,0);}

/* Single native worker, one child per parent in 0.16.0. The worker owns
 * a real PTY and /bin/sh as its child. GUI never blocks on a PTY read.
 * Command-oriented terminal; prompt-delimited response, not a VT emulator. */
enum term_state{T_INIT,T_READY,T_REQUEST,T_RUNNING,T_DEAD,T_ERROR};
struct term_mailbox{unsigned state,seq,len;int result;char command[128],response[TERM_CAP];};
_Static_assert(sizeof(struct term_mailbox)<WORKER_BYTES,"mailbox size");
static struct term_mailbox *mail;static long term_child=-1;static unsigned term_seq;static char term_log[TERM_CAP+1],term_line[127];static unsigned term_len,term_in;
static unsigned mb_state(const struct term_mailbox *m){return __atomic_load_n(&m->state,__ATOMIC_ACQUIRE);}
static void mb_set(struct term_mailbox *m,unsigned s){__atomic_store_n(&m->state,s,__ATOMIC_RELEASE);}
static void term_add(const char *p,unsigned n){for(unsigned i=0;i<n;i++){unsigned char c=(unsigned char)p[i];if(c=='\r')continue;if(c=='\b'){if(term_len&&term_log[term_len-1]!='\n')term_len--;continue;}if(c!='\n'&&(c<32||c>126))continue;if(term_len==TERM_CAP){unsigned k=0;while(k<term_len&&term_log[k]!='\n')k++;k=k<term_len?k+1:512;memmove(term_log,term_log+k,term_len-k);term_len-=k;}term_log[term_len++]=(char)c;}term_log[term_len]=0;}
static void term_puts(const char *s){term_add(s,(unsigned)strlen(s));}
static int term_send_bytes(unsigned f,const char *s,unsigned n){while(n){long r=vibe_write(f,s,n);if(r<=0)return -1;s+=r;n-=(unsigned)r;}return 0;}
static void mb_append(struct term_mailbox *m,const char *p,unsigned n){if(n>TERM_CAP)n=TERM_CAP;if(n>TERM_CAP-m->len){unsigned cut=n-(TERM_CAP-m->len);memmove(m->response,m->response+cut,m->len-cut);m->len-=cut;}memcpy(m->response+m->len,p,n);m->len+=n;}
static int term_read_prompt(unsigned f,struct term_mailbox *m){char b[128];m->len=0;for(;;){long n=vibe_read(f,b,sizeof(b));if(n<=0)return n==0?0:-1;mb_append(m,b,(unsigned)n);if(m->len>=5&&!memcmp(m->response+m->len-5,"\nvm> ",5)){/* Actual suffix is 5 bytes: newline + vm> + space. */return 1;}}}
static int term_worker_loop(struct term_mailbox *m){unsigned fd[2];if(vibe_pty_open(fd)){m->result=vibe_errno;mb_set(m,T_ERROR);return 1;}char *argv[]={"/bin/sh",0};char *env[]={"TERM=dumb","PATH=/bin:/sbin",0};long child=vibe_spawn_terminal(argv[0],argv,env,fd[1]);vibe_close(fd[1]);if(child<0){m->result=vibe_errno;vibe_close(fd[0]);mb_set(m,T_ERROR);return 1;}int r=term_read_prompt(fd[0],m);m->seq++;mb_set(m,r==1?T_READY:T_RUNNING);while(r==1){while(mb_state(m)!=T_REQUEST)vibe_nanosleep(20000000);mb_set(m,T_RUNNING);unsigned n=(unsigned)strlen(m->command);if(n>126||term_send_bytes(fd[0],m->command,n)||term_send_bytes(fd[0],"\n",1)){r=-1;break;}r=term_read_prompt(fd[0],m);m->seq++;if(r==1)mb_set(m,T_READY);}vibe_close(fd[0]);long rc=vibe_wait(child);m->result=(int)rc;if(r<0&&rc==0)m->result=1;mb_set(m,r<0?T_ERROR:T_DEAD);return r<0?1:0;}
static void term_start(void){if(term_child>=0)return;if(!mail){mail=vibe_map_any(WORKER_BYTES);if(!mail){term_puts("Cannot allocate PTY mailbox.\n");return;}}memset(mail,0,WORKER_BYTES);term_seq=0;desktop_native(VM_SYS_CHILD_EVENT,0,0,0);char *argv[]={"/disk/bin/desktop","--term-worker",0};long h=vibe_spawn_suspended(argv[0],argv,0);if(h<0){term_puts("Cannot start terminal worker.\n");return;}struct vm_share s={(uintptr_t)mail,WORKER_ADDR,WORKER_BYTES,VM_PROT_READ|VM_PROT_WRITE,0};if(vibe_share_child(h,&s)||vibe_child_control(h,VM_CHILD_RESUME)){desktop_native(VM_SYS_KILL_CHILD,(uint64_t)h,0,0);vibe_wait(h);term_puts("Cannot share terminal mailbox.\n");return;}term_child=h;term_puts("Connecting to native shell...\n");window_damage(TERM);}
static void term_poll(void);
static void term_submit(void){term_poll();if(!mail||term_child<0){term_start();return;}if(mb_state(mail)!=T_READY){notify("Terminal is busy");return;}cpstr(mail->command,sizeof(mail->command),term_line);term_in=0;term_line[0]=0;mb_set(mail,T_REQUEST);window_damage(TERM);}
static void term_poll(void){if(term_child<0||!mail)return;unsigned st=mb_state(mail);if(st!=T_DEAD&&st!=T_ERROR&&desktop_native(VM_SYS_CHILD_EVENT,0,0,0)==VM_SIGCHLD){st=mb_state(mail);if(st==T_DEAD||st==T_ERROR){if(mail->seq!=term_seq){term_seq=mail->seq;term_add(mail->response,mail->len);}}long rc=vibe_wait(term_child);term_child=-1;char e[80];vibe_snprintf(e,sizeof(e),st==T_DEAD||st==T_ERROR?"\nShell ended (%ld). Enter to restart.\n":"\nTerminal worker ended unexpectedly (%ld).\n",rc);term_puts(e);window_damage(TERM);if(exit_pending)quit=1;return;}if(st==T_READY||st==T_DEAD||st==T_ERROR){if(mail->seq!=term_seq){term_seq=mail->seq;term_add(mail->response,mail->len);window_damage(TERM);}if(st==T_DEAD||st==T_ERROR){int result=mail->result;vibe_wait(term_child);term_child=-1;char s[80];vibe_snprintf(s,sizeof(s),"\nShell ended (%d). Enter to restart.\n",result);term_puts(s);window_damage(TERM);if(exit_pending)quit=1;}}}
static void draw_term(window_t *w){int x=w->x+1,y=w->y+TITLE_BAR_HEIGHT+1,b=w->y+w->h-30;rect(x,y,w->w-2,w->h-TITLE_BAR_HEIGHT-2,BGTERM);int cols=max_i(1,(w->w-18)/8),rows=max_i(1,(b-y-10)/17);unsigned starts[64],lens[64],count=0,start=0;for(unsigned i=0;i<=term_len;i++){if(i==term_len||term_log[i]=='\n'||(int)(i-start)==cols){unsigned ix=count%ARR(starts);starts[ix]=start;lens[ix]=i-start;count++;start=i+(i<term_len&&term_log[i]=='\n');}}unsigned first=count>(unsigned)rows?count-(unsigned)rows:0;for(unsigned i=first;i<count;i++){unsigned ix=i%ARR(starts);for(unsigned j=0;j<lens[ix];j++)glyph(x+8+(int)j*8,y+5+(int)(i-first)*17,(unsigned char)term_log[starts[ix]+j],TGREEN,1);}rect(x,b,w->w-2,29,C(0x233d54));text(x+8,b+5,term_child>=0&&mail&&mb_state(mail)==T_READY?"> ":"...",TGREEN,1);int avail=max_i(1,cols-4);unsigned offset=term_in>(unsigned)avail?term_in-(unsigned)avail:0;text(x+32,b+5,term_line+offset,WHITE,1);if(focused_window==TERM)rect(x+32+(int)(term_in-offset)*8,b+7,1,14,TGREEN);}

/* Real kernel counters; 0.16.0 does not export CPU utilization. */
static struct {long free,blocks,blocksize,freeblocks,hits,misses,states[32];unsigned tasks;} mon;
static void monitor_refresh(void){mon.free=desktop_native(48,0,0,0);mon.blocks=desktop_native(49,3,0,0);mon.blocksize=desktop_native(49,2,0,0);mon.freeblocks=desktop_native(49,7,0,0);mon.hits=desktop_native(49,4,0,0);mon.misses=desktop_native(49,5,0,0);mon.tasks=0;for(unsigned i=0;i<32;i++){mon.states[i]=desktop_native(47,i,0,0);if(mon.states[i]>0)mon.tasks++;}window_damage(MONITOR);}
static void draw_monitor(window_t *w){int x=w->x+12,y=w->y+TITLE_BAR_HEIGHT+12;char s[80];text(x,y,"LIVE KERNEL COUNTERS",MUTED,0);vibe_snprintf(s,sizeof(s),"VM pool free: %u MiB",mon.free>0?(unsigned)((uint64_t)mon.free>>20):0);text(x,y+22,s,INK,0);vibe_snprintf(s,sizeof(s),"Disk free: %u KiB",mon.freeblocks>0&&mon.blocksize>0?(unsigned)(((uint64_t)mon.freeblocks*(uint64_t)mon.blocksize)>>10):0);text(x,y+42,s,INK,0);if(mon.blocks>0&&mon.freeblocks>=0){int width=w->w-26;roundrect(x,y+63,width,7,3,C(0xe0e8f0),255);int freew=(int)((uint64_t)width*(uint64_t)mon.freeblocks/(uint64_t)mon.blocks);roundrect(x,y+63,clamp(freew,0,width),7,3,C(0x369c83),255);}vibe_snprintf(s,sizeof(s),"Cache: %u hits / %u misses",mon.hits>0?(unsigned)mon.hits:0,mon.misses>0?(unsigned)mon.misses:0);text(x,y+79,s,MUTED,0);vibe_snprintf(s,sizeof(s),"Non-free TIDs: %u   |   raw states",mon.tasks);text(x,y+102,s,INK,0);int j=0;for(unsigned i=0;i<32&&y+126+j*18<w->y+w->h-17;i++)if(mon.states[i]>0){vibe_snprintf(s,sizeof(s),"TID %u      STATE %d",i+1,(int)mon.states[i]);text(x,y+123+j*18,s,MUTED,1);j++;}}

#include "network_ui.h"

/* Window decorations and z order from the original compositor's design.
 * Native callbacks render into the same clipped tile; no kapi pointers. */
static void draw_window(int i){window_t *w=&windows[i];if(!w->active||w->minimized||!intersects_clip(w->x-8,w->y-8,w->w+16,w->h+20))return;int x=w->x,y=w->y,ww=w->w,hh=w->h,focus=focused_window==i;shadow(x,y,ww,hh);roundrect(x,y,ww,hh,5,C(0xa6b1bc),255);roundrect(x+1,y+1,ww-2,hh-2,4,WHITE,255);roundrect(x+1,y+1,ww-2,TITLE_BAR_HEIGHT+3,4,focus?C(0xe8edf2):C(0xdce3e9),255);rect(x+1,y+TITLE_BAR_HEIGHT,ww-2,hh-TITLE_BAR_HEIGHT-2,WHITE);rect(x+1,y+TITLE_BAR_HEIGHT,ww-2,1,C(0xc9d2dc));roundrect(x+8,y+7,18,18,4,iconcolors[i],255);text(x+37,y+7,titles[i],focus?INK:MUTED,0);int bx=x+ww-82;line(bx+8,y+18,bx+19,y+18,INK);bx+=26;rect(bx+8,y+11,11,1,INK);rect(bx+8,y+20,11,1,INK);rect(bx+8,y+11,1,10,INK);rect(bx+18,y+11,1,10,INK);bx+=26;line(bx+8,y+11,bx+18,y+21,INK);line(bx+18,y+11,bx+8,y+21,INK);if(i==NOTES&&doc.modified)circle(x+ww-94,y+16,3,BLUE);damage_t old=clip;clip=intersect(old,(damage_t){x+1,y+TITLE_BAR_HEIGHT+1,x+ww-1,y+hh-2});switch(i){case NOTES:draw_note(w);break;case FILES:draw_files(w);break;case TERM:draw_term(w);break;case MONITOR:draw_monitor(w);break;case NETWORK:draw_network(w);break;}clip=old;for(int k=0;k<3;k++)rect(x+ww-5-k*3,y+hh-5,2,2,C(0xa5b7c8));for(int k=0;k<2;k++)rect(x+ww-5-k*3,y+hh-8,2,2,C(0xa5b7c8));}
#define DOCK_X 56
#define DOCK_W (MAX_WINDOWS*DOCK_STEP)
#define DOCK_Y (BOTTOM+4)
#define DOCK_STEP 142
#define MENU_X 8
#define MENU_W 440
#define MENU_H 318
#define MENU_Y (BOTTOM-MENU_H-4)
#define TRAY_X (SCREEN_WIDTH-230)
static void menu_damage(void){add_damage(MENU_X-9,MENU_Y-9,MENU_W+18,MENU_H+20);}
static void menu_toggle(void){menu_damage();menu_open=!menu_open;dock_damage();}
static void draw_menu(void){if(!menu_open)return;shadow(MENU_X,MENU_Y,MENU_W,MENU_H);roundrect(MENU_X,MENU_Y,MENU_W,MENU_H,6,C(0xb9c7d2),255);roundrect(MENU_X+1,MENU_Y+1,MENU_W-2,MENU_H-2,5,C(0xf0f4f7),255);int x=MENU_X+12,y=MENU_Y+12;text(x,y,"VibeMach  |  Applications",INK,0);rect(MENU_X+1,y+28,MENU_W-2,1,LINE);rect(MENU_X+1,y+29,117,MENU_H-91,C(0xe4ebf0));text(x,y+44,"Applications",INK,0);text(x,y+67,"System",MUTED,0);for(int i=0;i<MAX_WINDOWS;i++){int xx=MENU_X+126,yy=y+35+i*42;if(inside(mx,my,xx,yy,MENU_W-136,39))roundrect(xx,yy,MENU_W-136,39,4,C(0xc5e4f9),255);icon(i,xx+5,yy+5,29);text(xx+45,yy+10,titles[i],INK,0);}rect(MENU_X+1,MENU_Y+MENU_H-40,MENU_W-2,1,LINE);button(x,MENU_Y+MENU_H-32,146,"Exit desktop",0);text(MENU_X+198,MENU_Y+MENU_H-28,"Native session",MUTED,0);}
static void draw_dock(void){rect(0,BOTTOM,SCREEN_WIDTH,DOCK_HEIGHT,C(0xdde5eb));rect(0,BOTTOM,SCREEN_WIDTH,1,C(0xb4c3ce));roundrect(7,DOCK_Y,41,40,4,menu_open?C(0xc2def1):C(0xeaf0f4),255);line(18,DOCK_Y+11,29,DOCK_Y+20,BLUE);line(29,DOCK_Y+20,18,DOCK_Y+29,BLUE);line(24,DOCK_Y+11,35,DOCK_Y+20,BLUE);line(35,DOCK_Y+20,24,DOCK_Y+29,BLUE);for(int i=0;i<MAX_WINDOWS;i++){int x=DOCK_X+i*DOCK_STEP;int hot=inside(mx,my,x,DOCK_Y,DOCK_STEP-3,40);roundrect(x,DOCK_Y,DOCK_STEP-3,40,4,focused_window==i?C(0xc5def1):hot?C(0xeaf1f6):C(0xdde5eb),255);icon(i,x+5,DOCK_Y+5,30);text(x+42,DOCK_Y+12,labels[i],INK,0);if(windows[i].active)rect(x+4,DOCK_Y+37,DOCK_STEP-11,3,focused_window==i?BLUE:C(0x8ca6ba));}text(830,DOCK_Y+12,notice,MUTED,0);int tx=TRAY_X;rect(tx-8,DOCK_Y+4,1,30,C(0xc2ced8));for(int i=0;i<4;i++)rect(tx+i*5,DOCK_Y+25-i*4,3,4+i*4,wifi_ok&&wlan.state==VM_WIFI_CONNECTED?C(0x238e70):wired_ok?BLUE:MUTED);text(tx+24,DOCK_Y+12,"Network",INK,0);text(tx+95,DOCK_Y+12,panel_clock,INK,0);text(tx+162,DOCK_Y+12,"Exit",BLUE,0);}
/* Geometric wallpaper: a handful of opaque spans per scanline, no texture RAM. */
static void draw_background(void){for(int y=clip.y0;y<clip.y1;y++){uint32_t base=mix(C(0x203e58),C(0x81b7b2),(unsigned)y*255/(SCREEN_HEIGHT-1));rect(clip.x0,y,clip.x1-clip.x0,1,base);int a=SCREEN_WIDTH/5+y*3/4,b=SCREEN_WIDTH*3/4-y/3,c=SCREEN_WIDTH*7/8-y/2;rect(0,y,min_i(a,SCREEN_WIDTH),1,mix(base,C(0x193d50),105));rect(a,y,max_i(0,b-a),1,mix(base,C(0x3e8784),90));rect(c,y,SCREEN_WIDTH-c,1,mix(base,C(0xa4ced0),85));int d=SCREEN_WIDTH/2+y/2;rect(d,y,max_i(0,SCREEN_WIDTH-d),1,mix(base,C(0x579fa5),105));}}
static void draw_desktop(void){draw_background();for(int i=window_count-1;i>=0;i--)draw_window(window_order[i]);draw_dock();draw_menu();for(int y=0;y<16;y++)for(int x=0;x<16;x++){uint8_t v=cursor_bits[y*16+x];if(v)pixel(mx+x,my+y,v==1?C(0x152536):WHITE);}}
/* Recompose a clipped dirty region, rather than holding an 8 MiB scene
 * in the 256 KiB user image. Tiles are packed to the dirty width, so narrow
 * updates fit more rows per bounded syscall. VirtIO copies each tile into its retained
 * scanout; present once per damage union. Old/new cursor regions included. */
static int compose_damage(damage_t r){r=intersect(r,screen_rect());if(!nonempty(r))return 0;tile_x=r.x0;tile_stride=r.x1-r.x0;int tile_rows=(int)(ARR(pixels)/(unsigned)tile_stride);for(int y=r.y0;y<r.y1;y+=tile_rows){tile_y=y;clip=(damage_t){r.x0,y,r.x1,min_i(y+tile_rows,r.y1)};draw_desktop();struct vm_display_blit b={(uint32_t)r.x0,(uint32_t)y,(uint32_t)(r.x1-r.x0),(uint32_t)(clip.y1-y),(uint32_t)tile_stride*4,0,(uintptr_t)pixels};int ok=0;for(unsigned t=0;t<3000;t++){if(!vibe_display_blit(&b)){ok=1;break;}if(vibe_errno!=11)break;vibe_nanosleep(1000000);}if(!ok)return -1;blits++;painted_pixels+=(uint64_t)b.width*b.height;}for(unsigned t=0;t<3000;t++){if(!vibe_display_present()){frames++;return 0;}if(vibe_errno!=11)break;vibe_nanosleep(1000000);}return -1;}
static void choose_focus(void){focused_window=-1;for(int j=0;j<window_count;j++)if(windows[window_order[j]].active&&!windows[window_order[j]].minimized){focused_window=window_order[j];break;}}
static void open_window(int i){window_t *w=&windows[i];if(!w->active){w->active=1;w->minimized=0;window_order[window_count++]=i;if(i==FILES)files_refresh();}w->minimized=0;bring_to_front(i);if(i==TERM)term_start();if(i==MONITOR)monitor_refresh();if(i==NETWORK)wifi_status_refresh();window_damage(i);dock_damage();dock_damage();}
static void close_window(int i){window_t *w=&windows[i];if(i==NETWORK){wifi_wipe();if(probe_handle>=0)probe_finish("Link test cancelled");}if(i==NOTES&&doc.modified&&!closing_note){closing_note=1;note_msg("Unsaved: save, or close again to discard.");return;}if(i==NOTES&&doc.modified){doc.modified=0;if(note_load(note_path)){memset(&doc,0,sizeof(doc));note_safe=0;}}window_damage(i);for(int j=0;j<window_count;j++)if(window_order[j]==i){for(;j+1<window_count;j++)window_order[j]=window_order[j+1];window_count--;break;}w->active=w->minimized=0;if(focused_window==i)choose_focus();drag=resize=-1;selecting=0;dock_damage();request_redraw();}
static void minimize(int i){windows[i].minimized=1;if(focused_window==i)choose_focus();request_redraw();}
static void maximize(int i){window_t *w=&windows[i];window_damage(i);if(!w->maximized){w->restore_x=w->x;w->restore_y=w->y;w->restore_w=w->w;w->restore_h=w->h;w->x=6;w->y=TOP+6;w->w=SCREEN_WIDTH-12;w->h=BOTTOM-TOP-12;w->maximized=1;}else{w->x=w->restore_x;w->y=w->restore_y;w->w=w->restore_w;w->h=w->restore_h;w->maximized=0;}if(i==NOTES)note_dims();if(i==FILES)files_visible();window_damage(i);}
static void request_exit(void){wifi_wipe();if(probe_handle>=0)probe_finish("Link test cancelled");term_poll();if(doc.modified){open_window(NOTES);note_msg("Save or close unsaved document before exit.");return;}if(term_child>=0&&mail){if(mb_state(mail)!=T_READY){notify("Terminal busy; wait before exit");return;}cpstr(mail->command,sizeof(mail->command),"exit");exit_pending=1;mb_set(mail,T_REQUEST);notify("Closing native shell...");return;}quit=1;}
static void mouse_down(void){if(inside(mx,my,7,DOCK_Y,41,40)){menu_toggle();return;}if(menu_open){int hit=-1;if(inside(mx,my,MENU_X+126,MENU_Y+47,MENU_W-136,MAX_WINDOWS*42))hit=(my-MENU_Y-47)/42;int exit_hit=inside(mx,my,MENU_X+12,MENU_Y+MENU_H-32,146,24);menu_toggle();if(hit>=0&&hit<MAX_WINDOWS){open_window(hit);return;}if(exit_hit){request_exit();return;}if(inside(mx,my,MENU_X,MENU_Y,MENU_W,MENU_H))return;}if(inside(mx,my,TRAY_X,DOCK_Y,88,40)){open_window(NETWORK);return;}if(inside(mx,my,TRAY_X+150,DOCK_Y,64,40)){request_exit();return;}if(inside(mx,my,DOCK_X,DOCK_Y,DOCK_W,40)){int j=(mx-DOCK_X)/DOCK_STEP;if(j>=0&&j<MAX_WINDOWS){if(windows[j].active&&!windows[j].minimized&&focused_window==j)minimize(j);else open_window(j);}return;}int i=window_at_point(mx,my);if(i<0)return;bring_to_front(i);window_t *w=&windows[i];int x=mx-w->x,y=my-w->y;if(y<TITLE_BAR_HEIGHT){if(x>=w->w-30){close_window(i);return;}if(x>=w->w-56){maximize(i);return;}if(x>=w->w-82){minimize(i);return;}if(!w->maximized){drag=i;dx=x;dy=y;}return;}if(!w->maximized&&x>=w->w-13&&y>=w->h-13){resize=i;dx=w->w-x;dy=w->h-y;return;}if(i==NETWORK){network_click(w,mx,my);return;}if(i==NOTES){int base=TITLE_BAR_HEIGHT+1;if(y>=base+6&&y<base+30&&x>=10&&x<82){note_save();return;}if(y>=base+56&&my<w->y+w->h-25){unsigned row=doc.top+(unsigned)max_i(0,(y-base-56)/17),col=doc.left+(unsigned)max_i(0,(x-45)/8);note_move(&doc,note_at(&doc,row,col),keys.shift!=0);selecting=1;window_damage(i);}}else if(i==FILES){int base=TITLE_BAR_HEIGHT+1;if(y>=base+6&&y<base+30){if(x>=8&&x<52)files_up();else if(x>=57&&x<126)files_open();else if(x>=131&&x<206)files_refresh();}else if(y>=base+65&&my<w->y+w->h-25){unsigned row=file_top+(unsigned)(y-base-65)/23;if(row<file_count){file_sel=row;window_damage(i);}}}}
static void mouse_move(int xx,int yy){int ox=mx,oy=my;mx=clamp(xx,0,SCREEN_WIDTH-1);my=clamp(yy,0,SCREEN_HEIGHT-1);if(ox==mx&&oy==my)return;add_damage(ox,oy,16,16);add_damage(mx,my,16,16);if(oy>=BOTTOM||my>=BOTTOM)dock_damage();if(menu_open&&(inside(ox,oy,MENU_X,MENU_Y,MENU_W,MENU_H)||inside(mx,my,MENU_X,MENU_Y,MENU_W,MENU_H)))menu_damage();if(pressed&&drag>=0){window_t *w=&windows[drag];window_damage(drag);w->x=clamp(mx-dx,3,SCREEN_WIDTH-w->w-3);w->y=clamp(my-dy,TOP+2,BOTTOM-w->h);window_damage(drag);}else if(pressed&&resize>=0){window_t *w=&windows[resize];window_damage(resize);w->w=clamp(mx-w->x+dx,resize==NETWORK?460:MINW,SCREEN_WIDTH-w->x-3);w->h=clamp(my-w->y+dy,resize==NETWORK?490:MINH,BOTTOM-w->y);if(resize==NOTES)note_dims();if(resize==FILES)files_visible();window_damage(resize);}else if(pressed&&selecting){window_t *w=&windows[NOTES];unsigned row=doc.top+(unsigned)max_i(0,(my-w->y-TITLE_BAR_HEIGHT-57)/17),col=doc.left+(unsigned)max_i(0,(mx-w->x-45)/8);note_move(&doc,note_at(&doc,row,col),1);window_damage(NOTES);}}
static void handle_key(unsigned code,int value){unsigned *flag=0,bit=0;switch(code){case 42:flag=&keys.shift;bit=1;break;case 54:flag=&keys.shift;bit=2;break;case 29:flag=&keys.ctrl;bit=1;break;case 97:flag=&keys.ctrl;bit=2;break;case 56:flag=&keys.alt;bit=1;break;case 100:flag=&keys.alt;bit=2;break;default:break;}if(flag){if(value)*flag|=bit;else *flag&=~bit;return;}if(code==58){if(value==1)keys.caps^=1;return;}if(value!=1&&value!=2)return;if(code==1&&value==1){if(menu_open)menu_toggle();else request_exit();return;}if((code==125||code==126)&&value==1){menu_toggle();return;}if(keys.alt&&code==15&&value==1){for(int i=0;i<MAX_WINDOWS;i++){int j=(focused_window+1+i)%MAX_WINDOWS;if(windows[j].active&&!windows[j].minimized){bring_to_front(j);break;}}return;}if(code>=59&&code<=63&&keys.ctrl&&value==1){open_window((int)code-59);return;}if(focused_window==NETWORK){network_key(code);return;}if(focused_window==NOTES){int a=note_key(&doc,&keys,code,value);if(a==NOTE_SAVE)note_save();else if(a==NOTE_QUIT)close_window(NOTES);else if(a==NOTE_DRAW){closing_note=0;if(doc.modified)note_msg("Modified - Ctrl+S saves.");window_damage(NOTES);}else if(a==NOTE_FULL)note_msg("Document limit: 8192 bytes.");}else if(focused_window==FILES){if(code==103&&file_sel)file_sel--;else if(code==108&&file_sel+1<file_count)file_sel++;else if(code==28||code==96)files_open();else if(code==14)files_up();else if(code==63)files_refresh();files_visible();window_damage(FILES);}else if(focused_window==TERM){if(code==28||code==96)term_submit();else if(code==14&&term_in)term_line[--term_in]=0;else if(keys.ctrl&&code==38){term_len=0;term_log[0]=0;}else if(!keys.ctrl&&!keys.alt&&term_in<sizeof(term_line)-1){char c=note_ascii(code,keys.shift,keys.caps);if(c&&c!='\n'){term_line[term_in++]=c;term_line[term_in]=0;}}window_damage(TERM);}}
static void handle_input(const struct vm_input_event *e){if(exit_pending)return;if(e->type==VM_EV_REL){if(e->code==0)mouse_move(mx+clamp(e->value,-SCREEN_WIDTH,SCREEN_WIDTH),my);else if(e->code==1)mouse_move(mx,my+clamp(e->value,-SCREEN_HEIGHT,SCREEN_HEIGHT));else if(e->code==8&&focused_window==NETWORK&&wifi_ok){if(e->value>0&&wifi_top)wifi_top--;if(e->value<0&&wifi_top+4<scan.count)wifi_top++;window_damage(NETWORK);}else if(e->code==8&&focused_window==FILES){if(e->value>0&&file_sel)file_sel--;if(e->value<0&&file_sel+1<file_count)file_sel++;files_visible();window_damage(FILES);}}else if(e->type==VM_EV_KEY){if(e->code==272){if(e->value==1&&!pressed){pressed=1;mouse_down();}else if(e->value==0){pressed=0;drag=resize=-1;selecting=0;}}else if(e->code<256)handle_key(e->code,e->value);}}
static void refresh_clock(void){struct vm_time t={0};if(!vibe_clock_get(VM_CLOCK_REALTIME,&t)){char s[16];unsigned m=(unsigned)((t.seconds/60)%1440);vibe_snprintf(s,sizeof(s),"%02u:%02u",m/60,m%60);if(strcmp(s,panel_clock)){cpstr(panel_clock,sizeof(panel_clock),s);dock_damage();}}}
static void init_desktop(void){refresh_clock();windows[NOTES]=(window_t){.x=60,.y=100,.w=780,.h=590};windows[FILES]=(window_t){.x=900,.y=100,.w=670,.h=590};windows[TERM]=(window_t){.x=170,.y=370,.w=900,.h=560};windows[MONITOR]=(window_t){.x=1310,.y=460,.w=540,.h=440};windows[NETWORK]=(window_t){.x=1100,.y=120,.w=620,.h=550};wifi_status_refresh();note_dims();if(note_load(note_path)){note_safe=0;}open_window(FILES);open_window(NOTES);notify("Native desktop");request_redraw();}
int main(int argc,char **argv,char **env){(void)env;if(argc>1&&!strcmp(argv[1],"--term-worker"))return term_worker_loop((void *)(uintptr_t)WORKER_ADDR);int once=argc>1&&!strcmp(argv[1],"--once");struct vm_display_info d;int r=-1;for(unsigned i=0;i<300;i++){r=vibe_display_open(&d);if(!r||vibe_errno!=11)break;vibe_nanosleep(10000000);}if(r){vibe_printf("[DESKTOP] Cannot open GPU: %d\n",vibe_errno);return 1;}if(d.width!=SCREEN_WIDTH||d.height!=SCREEN_HEIGHT||d.stride!=SCREEN_WIDTH*4||d.format!=VM_PIX_XRGB8888){vibe_display_close();vibe_printf("[DESKTOP] Unsupported mode\n");return 1;}struct vm_input_info input={0};if(vibe_input_info(&input)){vibe_display_close();return 1;}unsigned dropped=input.dropped;init_desktop();vibe_printf("[DESKTOP] Native KDE-style desktop 1920x1080 ready; input devices=%u\n",input.devices);unsigned tick=0;struct vm_time mt={0};vibe_clock_get(VM_CLOCK_MONOTONIC,&mt);uint64_t monitor_at=mt.seconds*1000000000ull+mt.nanoseconds+1000000000ull;while(!quit){if(nonempty(damage)){damage_t rgn=damage;damage=(damage_t){0};if(compose_damage(rgn)){vibe_printf("[DESKTOP] GPU present failed errno=%d\n",vibe_errno);break;}if(once)break;}struct vm_input_event e;for(unsigned i=0;i<256&&!vibe_input_read(&e);i++){handle_input(&e);if(quit)break;}term_poll();probe_poll();if(++tick>=16){tick=0;refresh_clock();if(!vibe_input_info(&input)&&input.dropped!=dropped){dropped=input.dropped;keys.shift=keys.ctrl=keys.alt=0;pressed=selecting=0;drag=resize=-1;notify("Input overflow - retry");}}if(windows[MONITOR].active&&!windows[MONITOR].minimized&&drag<0&&resize<0&&!vibe_clock_get(VM_CLOCK_MONOTONIC,&mt)){uint64_t now=mt.seconds*1000000000ull+mt.nanoseconds;if(now>=monitor_at){monitor_refresh();refresh_clock();monitor_at=now+1000000000ull;}}if(!nonempty(damage)&&!quit)vibe_nanosleep(4000000);}if(term_child>=0&&mail&&mb_state(mail)==T_READY){cpstr(mail->command,sizeof(mail->command),"exit");mb_set(mail,T_REQUEST);for(unsigned t=0;t<200&&term_child>=0;t++){term_poll();vibe_nanosleep(20000000);}}wifi_wipe();if(probe_handle>=0)probe_finish("Link test cancelled");if(mail&&term_child<0)vibe_unmap(mail,WORKER_BYTES);vibe_printf("[DESKTOP] frames=%u blits=%u pixels=%llu\n",frames,blits,(unsigned long long)painted_pixels);if(vibe_display_close())return 1;return once||quit?0:1;}
