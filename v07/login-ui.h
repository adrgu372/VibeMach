// SPDX-License-Identifier: GPL-3.0-only
#include "abi/display_calls.h"
#include "abi/audio_calls.h"
struct glyph { unsigned off; int x,y,w,h,advance; };
#include "glyphs.inc"
#define NUSERS (sizeof users/sizeof users[0])
static struct vm_display_info screen;
static unsigned selected=1,shift,caps;
static int W,H,cx,cy,small,field,mouse_x,mouse_y,pointer,dirty;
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
static int limit(int x,int a,int b){return x<a?a:x>b?b:x;}
static uint32_t blend(uint32_t a,uint32_t b,int t){
    unsigned u=limit(t,0,256);
    return (((a&0xff00ff)*(256-u)+(b&0xff00ff)*u)>>8&0xff00ff)|
           (((a&0xff00)*(256-u)+(b&0xff00)*u)>>8&0xff00);
}
static void dot(int x,int y,uint32_t c,int a){
    if((unsigned)x>=(unsigned)W||(unsigned)y>=(unsigned)H)return;
    uint32_t *p=panel+y*W+x;
    *p=blend(*p,c,a);
}
static void box(int x,int y,int w,int h,int r,uint32_t c,int a){
    for(int j=0;j<h;j++)for(int i=0;i<w;i++){
        int dx=i<r?r-i-1:i>=w-r?i-w+r:0;
        int dy=j<r?r-j-1:j>=h-r?j-h+r:0;
        int cov=r?limit((r*r-dx*dx-dy*dy)*128/r,0,256):256;
        dot(x+i,y+j,c,a*cov/256);
    }
}
static void disc(int x,int y,int r,uint32_t c,int a){box(x-r,y-r,2*r,2*r,r,c,a);}
static int width(const char *s,int size){
    int n=0;
    for(;*s;s++)n+=fonts[size][*s-32].advance;
    return n;
}
static void label(int x,int base,const char *s,int size,uint32_t color){
    if(x<0)x=(W-width(s,size))/2;
    for(;*s;s++){
        const struct glyph *g=&fonts[size][*s-32];
        for(int j=0;j<g->h;j++)for(int i=0;i<g->w;i++){
            int alpha=pixels[g->off+j*g->w+i];
            if(alpha)dot(x+g->x+i,base+j+g->y,color,alpha+1);
        }
        x+=g->advance;
    }
}
// Piecewise linear alpine ridges in normalized 1024 x 1024 coordinates.
static const int ridge[4][17]={
    {495,432,526,475,540,524,603,650,686,617,558,490,527,452,401,485,428},
    {515,610,567,495,570,627,655,682,720,695,627,615,542,575,505,489,535},
    {648,617,701,688,747,710,756,780,768,741,703,735,665,624,633,554,605},
    {713,786,810,846,811,880,895,914,901,868,824,790,812,771,726,765,684}
};
static uint32_t landscape(int x,int y){
    int u=x*1024/W,v=y*1024/H,seg=u/64,k=u%64;
    int glow=limit(280-((u-840)*(u-840)+(v-500)*(v-500))/500,0,256);
    uint32_t c=blend(0x101535,0x5377ba,v/2);
    c=blend(c,0xec92a8,glow);
    c=blend(c,0x16b4b4,limit(176-u/2-(v-390)*(v-390)/900,0,176));
    static const uint32_t start[]={0x406591,0x293f74,0x182b54,0x0b162e};
    static const uint32_t end[]={0x886699,0x5e447c,0x353461,0x182042};
    for(int i=0;i<4;i++){
        int edge=(ridge[i][seg]*(64-k)+ridge[i][seg+1]*k)*H;
        int coverage=limit((y*65536-edge)/256+128,0,256);
        if(coverage){
            uint32_t rock=blend(start[i],end[i],u/4);
            rock=blend(rock,0x070f2a,limit((v-440-i*100)/2,0,150));
            int facet=ridge[i][seg+1]-ridge[i][seg];
            if(facet<0)rock=blend(rock,0xaacaff,limit(-facet/2-(v*64-edge/H)/400,0,55));
            c=blend(c,rock,coverage);
        }
    }
    int dx=u-512,dy=v-485;
    int shade=limit(190-dx*dx/460-dy*dy/1320,0,190);
    c=blend(c,0x071429,shade);
    unsigned hash=(x*32771u+y*193u)*2654435761u;
    if(v<399 && (hash>>19)==1 && (dx>125||dx< -125))c=blend(c,0xffffff,115);
    return c;
}
static void paint(int x,int y,int w,int h){
    for(int j=y;j<y+h;j++)for(int i=x;i<x+w;i++)panel[j*W+i]=landscape(i,j);
}
static void send_area(int x,int y,int w,int h){
    if(x<0){w+=x;x=0;}if(y<0){h+=y;y=0;}
    w=limit(w,0,W-x);h=limit(h,0,H-y);
    if(w<=0||h<=0)return;
    int rows=16384/w;
    for(int j=0;j<h;j+=rows){
        struct vm_display_blit rect={x,y+j,w,h-j<rows?h-j:rows,W*4,0,(uintptr_t)(panel+(y+j)*W+x)};
        if(retry(VM_SYS_DISPLAY_BLIT,&rect))_exit(1);
    }
}
static void present(void){
    if(pointer){
        uint32_t saved[16*22];
        int w=limit(W-mouse_x,0,16),h=limit(H-mouse_y,0,22);
        for(int j=0;j<h;j++)for(int i=0;i<w;i++){
            uint32_t *p=panel+(mouse_y+j)*W+mouse_x+i;
            saved[j*16+i]=*p;
            if((j<17&&i*4<=j*3&&(i<=5||j<=12))||(j>=10&&j<21&&i>=j/2-2&&i<=j/2+1))
                *p=i==0||i*4>=j*3-3||j==20?0x0b1425:0xffffff;
        }
        send_area(mouse_x,mouse_y,w,h);
        for(int j=0;j<h;j++)for(int i=0;i<w;i++)panel[(mouse_y+j)*W+mouse_x+i]=saved[j*16+i];
    }
    if(retry(VM_SYS_DISPLAY_PRESENT,NULL))_exit(1);
}
static int graphic_open(void){
    if(display(VM_SYS_DESKTOP_AUTO,NULL)!=1||retry(VM_SYS_DISPLAY_OPEN,&screen))return 0;
    W=screen.width;H=screen.height;
    if(W<320||H<240||W>1920||H>1080||screen.format!=VM_PIX_XRGB8888)goto fail;
    panel=malloc((size_t)W*H*4);
    if(!panel)goto fail;
    cx=W/2;cy=H/2-((H>=480)?40:13);small=H<480||W<550;
    field=small?276:370;mouse_x=cx;mouse_y=cy;
    paint(0,0,W,H);
    if(!small){
        for(int i=0;i<17;i++){
            disc(37+i,31+i*2,3,0x79e8fb,256);
            disc(53+i,63-i*2,3,0xb6abff,256);
        }
        label(84,55,"VibeMach",2,0xffffff);
        label(W-142,52,"US keyboard",0,0xe6f4ff);
        label(-1,H-40,"Switch account with Tab or arrows     /     Enter to sign in",0,0xd7e9fd);
    }
    dirty=1;
    return 1;
fail:
    display(VM_SYS_DISPLAY_CLOSE,NULL);return 0;
}
static int submit_y(void){return cy+(small?53:109);}
static int side(void){return small?90:133;}
static int near(int x,int y,int r){return (mouse_x-x)*(mouse_x-x)+(mouse_y-y)*(mouse_y-y)<r*r;}
static void arrow(int x,int y,int direction,int submit){
    int r=submit?20:17;
    disc(x,y,r,submit?0x70dcff:0xffffff,submit?256:54);
    for(int j=-6;j<=6;j++){
        int dx=direction*(3-(j<0?-j:j));
        for(int i=-1;i<=1;i++)dot(x+dx+i,y+j,submit?0x0a2448:0xffffff,i==1?150:256);
    }
    if(submit)box(x-8,y-1,12,2,0,0x0a2448,256);
}
static void render(unsigned count,int state){
    int top=cy-(small?54:81),bottom=submit_y()+77;
    int x=cx-field/2,y=submit_y();
    if(!dirty)paint(x-10,top,field+20,bottom-top);
    int radius=small?25:60;
    disc(cx,cy,radius+4,0xffffff,130);
    disc(cx,cy,radius+2,0x0e243e,256);
    disc(cx,cy,radius,selected?0x276da0:0x7053a4,256);
    const char *name=users[selected].name;
    char initial[2]={name[0]-32,0};
    label(-1,cy+(small?12:19),initial,small?3:4,0xffffff);
    arrow(cx-side(),cy,-1,0);arrow(cx+side(),cy,1,0);
    int size=small?1:3;
    while(size>0&&width(name,size)>field)size--;
    char shortname[36];
    if(width(name,size)>field){
        snprintf(shortname,sizeof shortname,"%.11s...%s",name,name+strlen(name)-8);name=shortname;
    }
    label(-1,cy+(small?62:110)-17,name,size,0xffffff);
    box(x,y,field,48,13,0x99deff,240);
    box(x+2,y+2,field-4,44,11,0x0e203b,250);
    if(!count)label(x+18,y+30,state==2?"Signing in...":"Password",1,0xb4c9df);
    int dots=limit(count,0,(field-78)/10);
    for(int i=0;i<dots;i++)disc(x+21+i*10,y+24,3,0xffffff,256);
    box(x+15+dots*10,y+13,2,22,0,0x6fdcff,256);
    arrow(x+field-25,y+24,1,1);
    if(state==1||state==3||caps)label(-1,y+68,state==1?"Incorrect password. Try again.":state==3?"Maximum 72 characters":"Caps Lock",0,0xffddb5);
    if(dirty)send_area(0,0,W,H);
    else send_area(x-10,top,field+20,bottom-top);
    dirty=0;present();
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
    int ox=mouse_x,oy=mouse_y,moved=0;
    for(;;){
        struct vm_input_event e;
        long rc=display(VM_SYS_INPUT_READ,&e);
        if(rc==-11){
            if(moved){send_area(ox,oy,16,22);present();ox=mouse_x;oy=mouse_y;moved=0;}
            usleep(10000);continue;
        }
        if(rc)_exit(1);
        if(e.type==VM_EV_REL&&(e.code==0||e.code==1)){
            int delta=limit(e.value,-2048,2048);
            if(!e.code)mouse_x=limit(mouse_x+delta,0,W-1);
            else mouse_y=limit(mouse_y+delta,0,H-1);
            pointer=moved=1;continue;
        }
        if(e.type!=VM_EV_KEY)continue;
        if(moved){send_area(ox,oy,16,22);ox=mouse_x;oy=mouse_y;moved=0;present();}
        unsigned c=e.code;
        if(c==42||c==54){
            unsigned bit=c==42?1:2;
            if(e.value)shift|=bit;else shift&=~bit;
            continue;
        }
        if(e.value!=1)continue;
        if(c==272){
            if(near(cx-side(),cy,25))c=105;
            else if(near(cx+side(),cy,25))c=106;
            else if(near(cx+field/2-25,submit_y()+24,23))c=28;
            else continue;
        }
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
