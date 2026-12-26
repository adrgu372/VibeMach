// SPDX-License-Identifier: GPL-3.0-only
#include "abi/display_calls.h"
#include "abi/audio_calls.h"
#include "../source/qemu/sdk/src/ui-font.h"
#define NUSERS (sizeof users/sizeof users[0])
static struct vm_display_info screen;
static unsigned selected=1,shift,caps;
static int W,H,X,Y,S;
static uint32_t *panel;
static long display(unsigned op,void *arg){
    return vm_musl_native(op,(uintptr_t)arg,0,0);
}
static int retry(unsigned op,void *arg){
    for(int i=0;i<500;i++){
        long r=display(op,arg);
        if(r!=-11)return (int)r;
        usleep(10000);
    }
    return -1;
}
static void box(int x,int y,int w,int h,int radius,uint32_t color){
    for(int j=0;j<h;j++){
        int dy=j<radius?radius-j-1:j>=h-radius?j-h+radius:0;
        int inset=0;
        while((radius-inset)*(radius-inset)+dy*dy>radius*radius)inset++;
        for(int i=inset;i<w-inset;i++)panel[(y+j)*W+x+i]=color;
    }
}
static int width(const char *p,int scale){
    int n=0;
    while(*p)n+=ui_glyphs[(unsigned char)*p++-32].advance*scale;
    return n;
}
static void label(int x,int y,const char *p,int scale,uint32_t color){
    if(x<0)x=(W-width(p,scale))/2;
    while(*p){
        const struct ui_glyph *g=&ui_glyphs[(unsigned char)*p++-32];
        for(int j=0;j<16;j++)for(int i=0;i<12;i++)
            if(g->row[j]&(1u<<i))box(x+i*scale,y+j*scale,scale,scale,0,color);
        x+=g->advance*scale;
    }
}
static int blit(uint32_t *src,int x,int y,int w,int h){
    int rows=16384/w;
    for(int j=0;j<h;j+=rows){
        struct vm_display_blit rect={x,y+j,w,h-j<rows?h-j:rows,w*4,0,(uintptr_t)(src+j*w)};
        if(retry(VM_SYS_DISPLAY_BLIT,&rect))return -1;
    }
    return 0;
}
static int graphic_open(void){
    if(display(VM_SYS_DESKTOP_AUTO,NULL)!=1||retry(VM_SYS_DISPLAY_OPEN,&screen))return 0;
    if(screen.width<320||screen.height<240||screen.width>1920||screen.height>1080||
       screen.format!=VM_PIX_XRGB8888)goto fail;
    S=screen.width>=760&&screen.height>=600?2:1;
    W=312*S;H=232*S;X=(screen.width-W)/2;Y=(screen.height-H)/2;
    panel=malloc(W*H*4);
    if(!panel)goto fail;
    // Paint the background once using an eight-row scratch area.
    for(unsigned y=0;y<screen.height;y+=8){
        unsigned h=screen.height-y<8?screen.height-y:8;
        for(unsigned j=0;j<h;j++)for(unsigned i=0;i<screen.width;i++){
            int u=i*256/screen.width,v=(y+j)*256/screen.height;
            int k=255-((u-48)*(u-48)+(v-40)*(v-40))/185;
            if(k<0)k=0;
            panel[j*screen.width+i]=0x091426+(k/22<<16)+(k/5<<8)+k/5+(u/10);
        }
        if(blit(panel,0,y,screen.width,h))goto fail;
    }
    return 1;
fail:
    free(panel);panel=NULL;display(VM_SYS_DISPLAY_CLOSE,NULL);return 0;
}
static void render(unsigned count,int state){
    const uint32_t white=0xf2f7ff,accent=0x5fe1c5,muted=0xa7bdd2;
    box(0,0,W,H,0,0x112339);
    box(0,0,W,H,14*S,0x39516a);
    box(S,S,W-2*S,H-2*S,13*S,0x112339);
    label(-1,13*S,"VibeMach",2*S,white);
    label(-1,48*S,"Select account",S,muted);
    box(22*S,68*S,268*S,29*S,7*S,0x1e354e);
    label(32*S,74*S,"<",S,accent);label(270*S,74*S,">",S,accent);
    const char *name=users[selected].name;
    int size=width(name,S)<=212*S?S:1;
    while(width(name,size)>212*S)name++;
    label(-1,82*S-8*size,name,size,white);
    label(23*S,103*S,"Password",S,white);
    label(210*S,103*S,caps?"CAPS LOCK":"US",S,caps?0xffbe73:muted);
    box(22*S,123*S,268*S,30*S,6*S,accent);
    box(23*S,124*S,266*S,28*S,5*S,0x091829);
    int dots=count>28?28:count;
    for(int i=0;i<dots;i++)box((32+8*i)*S,136*S,4*S,4*S,2*S,white);
    box((32+dots*8)*S,131*S,S,14*S,0,accent);
    box(22*S,164*S,268*S,30*S,7*S,accent);
    label(-1,171*S,state==2?"Signing in...":"Enter   /   Sign in",S,0x092439);
    label(-1,202*S,state==1?"Incorrect password. Try again.":state==3?"Maximum 72 characters":
          "Arrows   /   Account      Esc   /   Clear",S,state==1||state==3?0xffad98:muted);
    if(blit(panel,X,Y,W,H)||retry(VM_SYS_DISPLAY_PRESENT,NULL))_exit(1);
}
static int ascii_key(unsigned code){
    static const char lower[]="\0\0" "1234567890-=" "\0\0" "qwertyuiop[]" "\0\0" "asdfghjkl;'`" "\0" "\\zxcvbnm,./";
    static const char upper[]="\0\0" "!@#$%^&*()_+" "\0\0" "QWERTYUIOP{}" "\0\0" "ASDFGHJKL:\"~" "\0" "|ZXCVBNM<>?";
    if(code==57)return ' ';
    if(code==86)return shift?'|':'\\';
    if(code>=71&&code<=83)return "789-456+1230."[code-71];
    if(code==55)return '*';
    if(code==98)return '/';
    if(code>=sizeof lower-1)return 0;
    int letter=lower[code]>='a'&&lower[code]<='z';
    return (!!shift^(letter&&caps))?upper[code]:lower[code];
}
static void graphic_password(char *pass,int failed){
    unsigned n=0;
    wipe(pass,73);
    render(0,failed);
    if(!failed)puts("[LOGIN] Graphical login ready");
    fflush(stdout);
    for(;;){
        struct vm_input_event e;
        long rc=display(VM_SYS_INPUT_READ,&e);
        if(rc==-11){usleep(10000);continue;}
        if(rc)_exit(1);
        if(e.type!=VM_EV_KEY)continue;
        unsigned c=e.code;
        if(c==42||c==54){
            unsigned bit=c==42?1:2;
            if(e.value)shift|=bit;else shift&=~bit;
            continue;
        }
        if(e.value!=1)continue;
        if(c==28||c==96){
            if(!n)continue;
            render(0,2);return;
        }
        if(c==58)caps^=1;
        else if(c==1||c==15||c==103||c==105||c==106||c==108){
            if(c!=1)selected=(selected+((c==103||c==105||(c==15&&shift))?NUSERS-1:1))%NUSERS;
            wipe(pass,73);n=0;
        }else if(c==14){if(n)pass[--n]=0;}
        else {
            int ch=ascii_key(c);
            if(!ch)continue;
            if(n==72){render(n,3);continue;}
            pass[n++]=(char)ch;
        }
        render(n,0);
    }
}
