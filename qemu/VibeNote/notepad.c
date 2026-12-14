/* VibeNote: independent native VibeMach 0.16.0 ELF, no host GUI dependencies. */
#include "vibe/libc.h"
#include "vibe/ui.h"
#include "note_model.h"
#include "note_font.h"

#define W 640
#define H 480
#define TILE 24
#define TEXT_X 62
#define TEXT_Y 92
#define CELL_X 12
#define CELL_Y 16
#define EDIT_BOTTOM (TEXT_Y+NOTE_ROWS*CELL_Y)
#define C_BG 0xffe6edf5u
#define C_INK 0xff172d43u
#define C_MUTED 0xff536c83u
#define C_BLUE 0xff244d78u
#define C_WHITE 0xffffffffu
#define C_ACCENT 0xff2768a5u
#define C_SELECT 0xffc4def9u
#define C_LINE 0xfff0f4f9u

static struct note doc;
static struct note_keys keys;
static uint32_t pixels[W*TILE];
static struct vui_surface tile={pixels,W,TILE,W};
static int tile_y,mx=320,my=240,dragging,quit,close_pending;
static const char *path;
static char status[96];
static int exists;
static uint64_t file_inode;

static void message(const char *s){vibe_snprintf(status,sizeof(status),"%s",s);}
static void failure(const char *s,int err){vibe_snprintf(status,sizeof(status),"%s (errno %d)",s,err);vibe_printf("[NOTEPAD] %s\n",status);}

/* The existing shell uses these two native metadata calls: create (52)
 * and journaled exact replacement / put (58). Not Linux syscall numbers. */
#ifdef VIBENOTE_HOST_TEST
extern long note_mutation(unsigned op,const char *p,const void *b,unsigned n);
#else
static long note_mutation(unsigned op,const char *p,const void *b,unsigned n){
    register uint64_t x0 asm("x0")=(uintptr_t)p,x1 asm("x1")=(uintptr_t)b,x2 asm("x2")=n,x8 asm("x8")=op;
    asm volatile("svc #0":"+r"(x0),"+r"(x1),"+r"(x2):"r"(x8):"memory");
    return (long)x0;
}
#endif
static int load_doc(void){
    struct vm_stat st;
    if(vibe_lstat(path,&st)){
        if(vibe_errno==2){exists=0;message("New file - type here, then save.");return 0;}
        failure("Cannot inspect file",vibe_errno);return -1;
    }
    if((st.mode&0170000u)!=0100000u){failure("Not a regular file",22);return -1;}
    if(st.size>NOTE_MAX){failure("File exceeds 8192 bytes",27);return -1;}
    long fd=vibe_open(path,VM_O_READ);
    if(fd<0){failure("Cannot open file",vibe_errno);return -1;}
    unsigned n=0;
    for(;;){
        if(n==NOTE_MAX){char c;long r=vibe_read((unsigned)fd,&c,1);if(r!=0){int err=r<0?vibe_errno:27;vibe_close((unsigned)fd);failure("Cannot read whole file",err);return -1;}break;}
        long r=vibe_read((unsigned)fd,doc.data+n,NOTE_MAX-n);
        if(r<0){int err=vibe_errno;vibe_close((unsigned)fd);failure("Read failed",err);return -1;}
        if(!r)break;
        n+=(unsigned)r;
    }
    if(vibe_close((unsigned)fd)){failure("Close failed",vibe_errno);return -1;}
    for(unsigned i=0;i<n;i++){
        unsigned char c=(unsigned char)doc.data[i];
        if(c!='\n'&&c!='\t'&&(c<32||c>126)){failure("Only ASCII/LF text is supported",22);return -1;}
    }
    doc.len=n;doc.data[n]=0;exists=1;file_inode=st.inode;message("File opened - Ctrl+S or F2 saves.");
    return 0;
}
static void save_doc(void){
    struct vm_stat st;
    int r=vibe_lstat(path,&st);
    if(r&&vibe_errno!=2){failure("Cannot inspect save target",vibe_errno);return;}
    if((exists&&(r||(st.mode&0170000u)!=0100000u||st.inode!=file_inode))||(!exists&&!r)){
        failure("Target changed; reopen before saving",16);return;
    }
    long result=note_mutation(exists?58:52,path,doc.data,doc.len);
    if(result<0){failure("Save failed",(int)-result);return;}
    if(!vibe_lstat(path,&st)){exists=1;file_inode=st.inode;}
    else{exists=1;file_inode=0;}
    doc.modified=0;close_pending=0;
    vibe_snprintf(status,sizeof(status),"Saved %u bytes to disk.",doc.len);
    vibe_printf("[NOTEPAD] SAVED %u bytes: %s\n",doc.len,path);
}
static void request_quit(void){
    if(doc.modified&&!close_pending){close_pending=1;message("Unsaved changes! Save or press Esc again to discard.");}
    else quit=1;
}

static void rect(int x,int y,int w,int h,uint32_t color){
    if(y>=tile_y+(int)tile.height||y+h<=tile_y||x>=W||x+w<=0)return;
    vui_fill(&tile,(struct vui_rect){x,y-tile_y,w,h},color);
}
static void glyph(int x,int y,unsigned char ch,int scale,uint32_t color){
    if(ch=='\t')ch=' ';
    if(ch<32||ch>126)ch='?';
    if(y>=tile_y+(int)tile.height||y+7*scale<=tile_y)return;
    for(int row=0;row<7;row++){
        unsigned b=note_font[ch-32][row];
        for(int col=0;col<5;col++)if(b&(16u>>col))rect(x+col*scale,y+row*scale,scale,scale,color);
    }
}
static void text_at(int x,int y,const char *s,int scale,int maxchars,uint32_t color){
    for(int n=0;*s&&n<maxchars;n++,s++,x+=6*scale)glyph(x,y,(unsigned char)*s,scale,color);
}
static void button(int x,int y,int w,const char *s){
    rect(x,y,w,26,C_WHITE);rect(x,y+25,w,1,0xffa4b9ceu);
    text_at(x+8,y+6,s,2,(w-16)/12,C_BLUE);
}
static void paint_tile(void){
    rect(0,0,W,H,C_BG);
    rect(0,0,W,32,C_BLUE);text_at(14,9,"VibeNote",2,12,C_WHITE);
    text_at(158,12,"NATIVE NOTEPAD / ARM64",1,40,0xffc9e2f5u);
    if(doc.modified)text_at(528,9,"*",2,1,0xffffd477u);
    rect(592,3,44,26,0xffa03e4au);text_at(608,9,"X",2,1,C_WHITE);
    button(10,38,172,"Save Ctrl+S");button(190,38,130,"Close Esc");
    text_at(337,48,"Shift | Ctrl+A | arrows | F2",1,47,C_MUTED);
    rect(10,69,620,19,0xffd5e2efu);
    text_at(17,75,path,1,63,C_INK);
    rect(10,TEXT_Y-3,620,NOTE_ROWS*CELL_Y+6,C_WHITE);
    rect(10,TEXT_Y-3,44,NOTE_ROWS*CELL_Y+6,C_LINE);
    rect(54,TEXT_Y-3,1,NOTE_ROWS*CELL_Y+6,0xffcedbe7u);
    unsigned a=note_min(doc.pos,doc.mark),b=note_max(doc.pos,doc.mark);
    unsigned row=doc.top,p=note_line(&doc,row),last=note_row(&doc,doc.len);
    for(unsigned j=0;j<NOTE_ROWS&&row<=last;j++,row++){
        int y=TEXT_Y+(int)j*CELL_Y;
        unsigned end=note_end(&doc,p),size=end-p;
        if(y+CELL_Y>tile_y&&y<tile_y+(int)tile.height){
            char number[16];vibe_snprintf(number,sizeof(number),"%u",row+1);
            text_at(16,y+5,number,1,6,C_MUTED);
            for(unsigned c=0;c<NOTE_COLS;c++){
                unsigned at=doc.left+c;
                if(at>size)break;
                unsigned index=p+at;
                int x=TEXT_X+(int)c*CELL_X;
                if(index>=a&&index<b)rect(x,y,CELL_X,CELL_Y,C_SELECT);
                if(at<size)glyph(x+1,y+1,(unsigned char)doc.data[index],2,C_INK);
                if(index==doc.pos)rect(x,y+1,2,CELL_Y-2,C_ACCENT);
            }
        }
        p=end<doc.len?end+1:end;
    }
    rect(0,435,W,45,0xffd5e2efu);
    char info[96];
    vibe_snprintf(info,sizeof(info),"Line %u  Col %u  |  %u/%u bytes  |  US ASCII / LF",note_row(&doc,doc.pos)+1,doc.pos-note_start(&doc,doc.pos)+1,doc.len,NOTE_MAX);
    text_at(12,443,info,1,102,C_MUTED);
    text_at(12,461,status,1,102,close_pending?0xff963441u:C_INK);
    /* High contrast pointer, rendered by the native app, not by the host. */
    for(int i=0;i<13;i++){
        int n=i<8?i+1:3;rect(mx,my+i,n+2,1,0xff132b40u);
        if(i>0&&i<12)rect(mx+1,my+i,n,1,C_WHITE);
    }
}
static int render(void){
    for(tile_y=0;tile_y<H;tile_y+=TILE){
        tile.height=(unsigned)(H-tile_y)<TILE?(unsigned)(H-tile_y):TILE;
        paint_tile();
        struct vm_display_blit b={0,(uint32_t)tile_y,W,tile.height,W*4,0,(uintptr_t)pixels};
        if(vibe_display_blit(&b)){failure("Display blit failed",vibe_errno);return -1;}
    }
    for(unsigned i=0;i<300;i++){
        if(!vibe_display_present())return 0;
        if(vibe_errno!=11)break;
        vibe_nanosleep(10000000);
    }
    failure("Display present failed",vibe_errno);return -1;
}
static int clip_coord(int64_t v,int limit){return v<0?0:v>=limit?limit-1:(int)v;}
static void point_caret(int select){
    unsigned row=doc.top+(unsigned)(my-TEXT_Y)/CELL_Y;
    unsigned col=doc.left+(unsigned)(mx<TEXT_X?0:mx-TEXT_X+CELL_X/2)/CELL_X;
    note_move(&doc,note_at(&doc,row,col),select);
}
static int editor_hit(void){return mx>=10&&mx<630&&my>=TEXT_Y&&my<(int)EDIT_BOTTOM;}
static int input_event(const struct vm_input_event *e){
    if(e->type==VM_EV_REL){
        if(e->code==0)mx=clip_coord((int64_t)mx+e->value,W);
        else if(e->code==1)my=clip_coord((int64_t)my+e->value,H);
        else if(e->code==8){
            int64_t v=(int64_t)doc.top-(int64_t)e->value*3;
            unsigned last=note_row(&doc,doc.len);doc.top=v<0?0:v>last?last:(unsigned)v;
        }else return 0;
        if(dragging&&editor_hit()&&(e->code==0||e->code==1))point_caret(1);
        return 1;
    }
    if(e->type!=VM_EV_KEY)return 0;
    if(e->code==272){
        if(!e->value){dragging=0;return 0;}
        if(e->value!=1)return 0;
        if(my>=38&&my<64&&mx>=10&&mx<182)save_doc();
        else if((my>=38&&my<64&&mx>=190&&mx<320)||(my<32&&mx>=592))request_quit();
        else if(editor_hit()){point_caret(keys.shift!=0);dragging=1;close_pending=0;}
        return 1;
    }
    int action=note_key(&doc,&keys,e->code,e->value);
    switch(action){
    case NOTE_SAVE:save_doc();return 1;
    case NOTE_QUIT:request_quit();return 1;
    case NOTE_FULL:message("Buffer full (8192 bytes). Delete text before adding.");return 1;
    case NOTE_DRAW:close_pending=0;if(doc.modified)message("Modified - Ctrl+S to save.");return 1;
    default:return 0;
    }
}
int main(int argc,char **argv,char **envp){
    (void)envp;
    path=argc>1?argv[1]:"/disk/notepad.txt";
    if(argc>2||strlen(path)<7||strlen(path)>63||memcmp(path,"/disk/",6)){
        vibe_printf("Usage: run /disk/bin/notepad [/disk/path.txt]\n");return 2;
    }
    if(load_doc())return 1;
    struct vm_display_info d;
    int rc=-1;
    for(unsigned i=0;i<300;i++){
        rc=vibe_display_open(&d);if(!rc||vibe_errno!=11)break;vibe_nanosleep(10000000);
    }
    if(rc){failure("Cannot open display (enable VirtIO GPU)",vibe_errno);return 1;}
    if(d.width!=W||d.height!=H||d.format!=VM_PIX_XRGB8888){vibe_display_close();vibe_printf("[NOTEPAD] Unsupported display mode\n");return 1;}
    struct vm_input_info input;
    if(vibe_input_info(&input)){failure("Cannot open input",vibe_errno);vibe_display_close();return 1;}
    vibe_printf("[NOTEPAD] Native editor ready; input devices=%u; %s\n",input.devices,path);
    if(input.devices<2)message("Missing input device: enable VirtIO keyboard and mouse.");
    rc=render();
    uint32_t dropped=input.dropped;
    while(!rc&&!quit){
        struct vm_input_event e;int dirty=0;
        for(unsigned i=0;i<256&&!vibe_input_read(&e);i++){dirty|=input_event(&e);if(quit)break;}
        if(quit)break;
        if(!vibe_input_info(&input)&&input.dropped!=dropped){dropped=input.dropped;keys.shift=keys.ctrl=keys.alt=0;dragging=0;message("Input queue overflow; release modifier keys and retry.");dirty=1;}
        if(dirty)rc=render();
        vibe_nanosleep(20000000);
    }
    if(vibe_display_close()){failure("Display close failed",vibe_errno);return 1;}
    if(!rc)vibe_printf("[NOTEPAD] closed\n");
    return rc?1:0;
}
