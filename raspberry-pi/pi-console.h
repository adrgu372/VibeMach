#ifndef VM_PI_CONSOLE_H
#define VM_PI_CONSOLE_H
#include <stdint.h>
#include <string.h>
#define PC_W 80u
#define PC_H 24u
#define PC_ALL ((1u<<PC_H)-1)
struct pc_cell {uint8_t ch,fg,bg;};
struct pc_console {
    struct pc_cell cell[PC_H][PC_W],saved[PC_H][PC_W];
    unsigned x,y,sx,sy,oldx,oldy,top,bottom,fg,bg,reverse,bold,visible,wrap,alt,parser,private,count,params[12],dirty,cursor_keys;
};
static inline unsigned pc_min(unsigned a,unsigned b){return a<b?a:b;}
static inline struct pc_cell pc_make(struct pc_console *c,unsigned ch){
    unsigned f=c->fg,b=c->bg;if(c->bold&&f<8)f+=8;if(c->reverse){unsigned t=f;f=b;b=t;}return(struct pc_cell){(uint8_t)ch,(uint8_t)f,(uint8_t)b};
}
static inline void pc_clear(struct pc_console *c,unsigned row,unsigned first,unsigned end){
    if(row>=PC_H)return;end=pc_min(end,PC_W);
    for(unsigned i=first;i<end;i++)c->cell[row][i]=pc_make(c,' ');
    c->dirty|=1u<<row;
}
static inline void pc_screen_clear(struct pc_console *c){for(unsigned i=0;i<PC_H;i++)pc_clear(c,i,0,PC_W);}
static inline void pc_init(struct pc_console *c){
    memset(c,0,sizeof(*c));c->fg=7;c->bottom=PC_H-1;c->visible=1;c->wrap=1;pc_screen_clear(c);
}
static inline void pc_scroll(struct pc_console *c,unsigned top,unsigned bottom,unsigned n,int down){
    if(top>bottom||bottom>=PC_H)return;n=pc_min(n,bottom-top+1);
    if(!n)return;
    unsigned rows=bottom-top+1-n;
    if(down){memmove(c->cell[top+n],c->cell[top],rows*sizeof(c->cell[0]));for(unsigned i=top;i<top+n;i++)pc_clear(c,i,0,PC_W);}
    else{memmove(c->cell[top],c->cell[top+n],rows*sizeof(c->cell[0]));for(unsigned i=bottom+1-n;i<=bottom;i++)pc_clear(c,i,0,PC_W);}
    for(unsigned i=top;i<=bottom;i++)c->dirty|=1u<<i;
}
static inline void pc_line(struct pc_console *c){if(c->y==c->bottom)pc_scroll(c,c->top,c->bottom,1,0);else c->y=pc_min(c->y+1,PC_H-1);}
static inline void pc_revision(struct pc_console *c,int on){
    if(on&&!c->alt){memcpy(c->saved,c->cell,sizeof(c->saved));c->oldx=c->x;c->oldy=c->y;c->x=c->y=0;c->alt=1;pc_screen_clear(c);}
    else if(!on&&c->alt){memcpy(c->cell,c->saved,sizeof(c->saved));c->x=c->oldx;c->y=c->oldy;c->alt=0;c->dirty=PC_ALL;}
}
static inline unsigned pc_arg(struct pc_console *c,unsigned i,unsigned standard){return i<c->count&&c->params[i]?c->params[i]:standard;}
static inline void pc_csi(struct pc_console *c,unsigned f){
    unsigned n=pc_arg(c,0,1),p=c->params[0],x=pc_min(c->x,PC_W-1);
    if(c->private){if(f=='h'||f=='l')for(unsigned i=0;i<c->count;i++){unsigned a=c->params[i];if(a==1)c->cursor_keys=f=='h';else if(a==25)c->visible=f=='h';else if(a==7)c->wrap=f=='h';else if(a==47||a==1047||a==1049)pc_revision(c,f=='h');}return;}
    switch(f){
    case 'H':case 'f':c->y=pc_min(n-1,PC_H-1);c->x=pc_min(pc_arg(c,1,1)-1,PC_W-1);break;
    case 'A':c->y=c->y>n?c->y-n:0;break;case 'B':c->y=pc_min(c->y+n,PC_H-1);break;
    case 'C':c->x=pc_min(x+n,PC_W-1);break;case 'D':c->x=x>n?x-n:0;break;
    case 'E':c->y=pc_min(c->y+n,PC_H-1);c->x=0;break;case 'F':c->y=c->y>n?c->y-n:0;c->x=0;break;
    case 'G':case '`':c->x=pc_min(n-1,PC_W-1);break;case 'd':c->y=pc_min(n-1,PC_H-1);break;
    case 'J':if(p==2||p==3)pc_screen_clear(c);else if(!p){pc_clear(c,c->y,x,PC_W);for(unsigned i=c->y+1;i<PC_H;i++)pc_clear(c,i,0,PC_W);}
        else if(p==1){for(unsigned i=0;i<c->y;i++)pc_clear(c,i,0,PC_W);pc_clear(c,c->y,0,x+1);}break;
    case 'K':if(!p)pc_clear(c,c->y,x,PC_W);else if(p==1)pc_clear(c,c->y,0,x+1);else if(p==2)pc_clear(c,c->y,0,PC_W);break;
    case 'X':pc_clear(c,c->y,x,x+n);break;
    case 'P':n=pc_min(n,PC_W-x);memmove(&c->cell[c->y][x],&c->cell[c->y][x+n],(PC_W-x-n)*sizeof(struct pc_cell));pc_clear(c,c->y,PC_W-n,PC_W);break;
    case '@':n=pc_min(n,PC_W-x);memmove(&c->cell[c->y][x+n],&c->cell[c->y][x],(PC_W-x-n)*sizeof(struct pc_cell));pc_clear(c,c->y,x,x+n);break;
    case 'L':if(c->y>=c->top&&c->y<=c->bottom)pc_scroll(c,c->y,c->bottom,n,1);break;
    case 'M':if(c->y>=c->top&&c->y<=c->bottom)pc_scroll(c,c->y,c->bottom,n,0);break;
    case 'S':pc_scroll(c,c->top,c->bottom,n,0);break;case 'T':pc_scroll(c,c->top,c->bottom,n,1);break;
    case 'r':{unsigned top=n-1,bottom=pc_arg(c,1,PC_H)-1;if(top<bottom&&bottom<PC_H){c->top=top;c->bottom=bottom;c->x=c->y=0;}break;}
    case 's':c->sx=x;c->sy=c->y;break;case 'u':c->x=c->sx;c->y=c->sy;break;
    case 'm':for(unsigned i=0;i<c->count;i++){unsigned a=c->params[i];if(!a){c->fg=7;c->bg=c->bold=c->reverse=0;}else if(a==1)c->bold=1;else if(a==22)c->bold=0;else if(a==7)c->reverse=1;else if(a==27)c->reverse=0;else if(a>=30&&a<=37)c->fg=a-30;else if(a>=40&&a<=47)c->bg=a-40;else if(a>=90&&a<=97)c->fg=a-90+8;else if(a>=100&&a<=107)c->bg=a-100+8;else if(a==39)c->fg=7;else if(a==49)c->bg=0;}break;
    default:break;
    }
}
static inline void pc_feed(struct pc_console *c,unsigned ch){
    unsigned prior=c->y;
    if(c->parser==3){c->parser=0;goto done;} /* character-set designation */
    if(c->parser==4){if(ch==7)c->parser=0;else if(ch==27)c->parser=5;goto done;} /* OSC */
    if(c->parser==5){c->parser=ch=='\\'?0:4;goto done;}
    if(ch==27){c->parser=1;goto done;}
    if(c->parser==1){c->parser=0;if(ch=='['){c->parser=2;c->count=1;c->private=0;memset(c->params,0,sizeof(c->params));}
        else if(ch==']')c->parser=4;else if(ch=='('||ch==')')c->parser=3;
        else if(ch=='7'){c->sx=c->x;c->sy=c->y;}else if(ch=='8'){c->x=pc_min(c->sx,PC_W-1);c->y=pc_min(c->sy,PC_H-1);}
        else if(ch=='D')pc_line(c);else if(ch=='M'){if(c->y==c->top)pc_scroll(c,c->top,c->bottom,1,1);else if(c->y)c->y--;}
        else if(ch=='c')pc_init(c);goto done;}
    if(c->parser==2){if(ch=='?'&&!c->params[0]&&c->count==1)c->private=1;
        else if(ch>='0'&&ch<='9'){unsigned *v=&c->params[c->count-1];*v=pc_min(*v*10+ch-'0',9999);}
        else if(ch==';'){if(c->count<12)c->count++;}
        else if(ch>=0x40&&ch<=0x7e){pc_csi(c,ch);c->parser=0;}else if(ch<0x20)c->parser=0;goto done;}
    if(ch=='\r')c->x=0;else if(ch=='\n'||ch=='\v'||ch=='\f')pc_line(c);
    else if(ch=='\b'){if(c->x)c->x--;}else if(ch=='\t')c->x=pc_min(PC_W-1,(c->x+8)&~7u);
    else if(ch>=32&&ch<127){if(c->x>=PC_W){if(c->wrap){c->x=0;pc_line(c);}else c->x=PC_W-1;}c->cell[c->y][c->x++]=pc_make(c,ch);}
done:c->dirty|=(1u<<prior)|(1u<<c->y);
}
#endif
