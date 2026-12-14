#ifndef VIBENOTE_MODEL_H
#define VIBENOTE_MODEL_H
#include <stddef.h>
#include <stdint.h>
#define NOTE_MAX 8192u
/* Dimensions supplied by the window manager. */
static unsigned note_cols=47u, note_rows=21u;
#define NOTE_COLS note_cols
#define NOTE_ROWS note_rows
struct note {
    char data[NOTE_MAX+1];
    unsigned len, pos, mark, top, left;
    int modified;
};
struct note_keys { unsigned shift, ctrl, alt, caps; };
enum note_action { NOTE_NONE, NOTE_DRAW, NOTE_SAVE, NOTE_QUIT, NOTE_FULL };
static unsigned note_min(unsigned a,unsigned b){return a<b?a:b;}
static unsigned note_max(unsigned a,unsigned b){return a>b?a:b;}
static unsigned note_start(const struct note *n,unsigned p){while(p&&n->data[p-1]!='\n')p--;return p;}
static unsigned note_end(const struct note *n,unsigned p){while(p<n->len&&n->data[p]!='\n')p++;return p;}
static unsigned note_row(const struct note *n,unsigned p){unsigned r=0;for(unsigned i=0;i<p;i++)if(n->data[i]=='\n')r++;return r;}
static unsigned note_line(const struct note *n,unsigned row){unsigned p=0;while(row&&p<n->len){if(n->data[p++]=='\n')row--;}return p;}
static unsigned note_at(const struct note *n,unsigned row,unsigned col){unsigned p=note_line(n,row),end=note_end(n,p);return p+note_min(col,end-p);}
static void note_visible(struct note *n){
    unsigned row=note_row(n,n->pos),col=n->pos-note_start(n,n->pos);
    if(row<n->top)n->top=row;else if(row-n->top>=NOTE_ROWS)n->top=row-NOTE_ROWS+1;
    if(col<n->left)n->left=col;else if(col-n->left>=NOTE_COLS)n->left=col-NOTE_COLS+1;
}
static void note_move(struct note *n,unsigned p,int select){n->pos=note_min(p,n->len);if(!select)n->mark=n->pos;note_visible(n);}
static int note_insert(struct note *n,const char *s,unsigned count){
    unsigned a=note_min(n->pos,n->mark),b=note_max(n->pos,n->mark);
    if(count>NOTE_MAX-(n->len-(b-a)))return NOTE_FULL;
    memmove(n->data+a+count,n->data+b,n->len-b+1);
    if(count)memcpy(n->data+a,s,count);
    n->len=n->len-(b-a)+count;n->pos=n->mark=a+count;
    if(count||b>a)n->modified=1;
    note_visible(n);return NOTE_DRAW;
}
static int note_erase(struct note *n,int back){
    if(n->pos==n->mark){if(back){if(!n->pos)return NOTE_NONE;n->mark=n->pos-1;}else{if(n->pos==n->len)return NOTE_NONE;n->mark=n->pos+1;}}
    return note_insert(n,"",0);
}
/* Linux evdev codes, as delivered by VibeMach's native VirtIO input ABI. */
static char note_ascii(unsigned key,unsigned shift,unsigned caps){
    static const char normal[128] = {
        [2]='1',[3]='2',[4]='3',[5]='4',[6]='5',[7]='6',[8]='7',[9]='8',[10]='9',[11]='0',[12]='-',[13]='=',
        [16]='q',[17]='w',[18]='e',[19]='r',[20]='t',[21]='y',[22]='u',[23]='i',[24]='o',[25]='p',[26]='[',[27]=']',
        [30]='a',[31]='s',[32]='d',[33]='f',[34]='g',[35]='h',[36]='j',[37]='k',[38]='l',[39]=';',[40]='\'',[41]='`',[43]='\\',
        [44]='z',[45]='x',[46]='c',[47]='v',[48]='b',[49]='n',[50]='m',[51]=',',[52]='.',[53]='/',[57]=' ',
        [55]='*',[74]='-',[78]='+',[96]='\n',[98]='/'
    };
    static const char shifted[128] = {
        [2]='!',[3]='@',[4]='#',[5]='$',[6]='%',[7]='^',[8]='&',[9]='*',[10]='(',[11]=')',[12]='_',[13]='+',
        [26]='{',[27]='}',[39]=':',[40]='"',[41]='~',[43]='|',[51]='<',[52]='>',[53]='?'
    };
    if(key>=128)return 0;
    char c=normal[key];
    if(c>='a'&&c<='z')return (!!shift^!!caps)?(char)(c-'a'+'A'):c;
    return shift&&shifted[key]?shifted[key]:c;
}
static int note_key(struct note *n,struct note_keys *k,unsigned code,int value){
    unsigned bit=0,*flags=0;
    switch(code){case 42:flags=&k->shift;bit=1;break;case 54:flags=&k->shift;bit=2;break;
    case 29:flags=&k->ctrl;bit=1;break;case 97:flags=&k->ctrl;bit=2;break;
    case 56:flags=&k->alt;bit=1;break;case 100:flags=&k->alt;bit=2;break;default:break;}
    if(flags){if(value)*flags|=bit;else *flags&=~bit;return NOTE_NONE;}
    if(code==58){if(value==1)k->caps^=1;return NOTE_NONE;}
    if(value!=1&&value!=2)return NOTE_NONE;
    if(code==1||(k->ctrl&&code==16))return value==1?NOTE_QUIT:NOTE_NONE;
    if(code==60||(k->ctrl&&code==31))return value==1?NOTE_SAVE:NOTE_NONE;
    if(k->ctrl&&code==30){n->mark=0;n->pos=n->len;note_visible(n);return NOTE_DRAW;}
    if(k->alt)return NOTE_NONE;
    unsigned p=n->pos,row=note_row(n,p),col=p-note_start(n,p),target=p;
    switch(code){
    case 105:target=!k->shift&&n->pos!=n->mark?note_min(n->pos,n->mark):p?p-1:0;break;
    case 106:target=!k->shift&&n->pos!=n->mark?note_max(n->pos,n->mark):note_min(p+1,n->len);break;
    case 103:target=row?note_at(n,row-1,col):0;break;
    case 108:target=row<note_row(n,n->len)?note_at(n,row+1,col):n->len;break;
    case 102:target=k->ctrl?0:note_start(n,p);break;
    case 107:target=k->ctrl?n->len:note_end(n,p);break;
    case 104:target=note_at(n,row>NOTE_ROWS?row-NOTE_ROWS:0,col);break;
    case 109:target=note_at(n,note_min(row+NOTE_ROWS,note_row(n,n->len)),col);break;
    default:goto text;
    }
    note_move(n,target,k->shift!=0);return NOTE_DRAW;
text:
    if(k->ctrl)return NOTE_NONE;
    if(code==14)return note_erase(n,1);
    if(code==111)return note_erase(n,0);
    if(code==28||code==96)return note_insert(n,"\n",1);
    if(code==15){unsigned spaces=4-col%4;return note_insert(n,"    ",spaces);}
    char c=note_ascii(code,k->shift,k->caps);
    return c?note_insert(n,&c,1):NOTE_NONE;
}
#endif
