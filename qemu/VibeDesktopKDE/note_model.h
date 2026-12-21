#ifndef VIBENOTE_MODEL_H
#define VIBENOTE_MODEL_H
#include <stddef.h>
#include <stdint.h>
/* Dynamic UTF-8 document model. Memory is owned by the process heap. */
#define NOTE_MAX (4u*1024u*1024u)
#define NOTE_COLS note_cols
#define NOTE_ROWS note_rows
static unsigned note_cols=47u, note_rows=21u;
struct note {
    char *data;
    unsigned len, cap, pos, mark, top, left;
    unsigned top_off, top_row;
    int modified, top_valid;
};
struct note_keys { unsigned shift, ctrl, alt, caps; };
enum note_action { NOTE_NONE, NOTE_DRAW, NOTE_SAVE, NOTE_QUIT, NOTE_FULL };
static unsigned note_min(unsigned a,unsigned b){return a<b?a:b;}
static unsigned note_max(unsigned a,unsigned b){return a>b?a:b;}
static unsigned note_char_bytes(unsigned char c){
    if(c<0x80)return 1;
    if((c&0xe0)==0xc0)return 2;
    if((c&0xf0)==0xe0)return 3;
    if((c&0xf8)==0xf0)return 4;
    return 1;
}
static int note_cont(unsigned char c){return (c&0xc0)==0x80;}
static unsigned note_prev_pos(const struct note *n,unsigned p){
    if(!p||!n->data)return 0;
    p--;
    while(p>0&&note_cont((unsigned char)n->data[p]))p--;
    return p;
}
static unsigned note_next_pos(const struct note *n,unsigned p){
    if(!n->data||p>=n->len)return n->len;
    unsigned k=note_char_bytes((unsigned char)n->data[p]);
    if(p+k>n->len)k=1;
    return p+k;
}
static unsigned note_utf8_valid(const char *s,unsigned n){
    const unsigned char *p=(const unsigned char *)s;
    for(unsigned i=0;i<n;){
        unsigned char c=p[i];unsigned k;
        if(c<0x80){i++;continue;}
        if((c&0xe0)==0xc0){if(c<0xc2)return 0;k=2;}
        else if((c&0xf0)==0xe0){if(c>0xef)return 0;k=3;}
        else if((c&0xf8)==0xf0){if(c<0xf0||c>0xf4)return 0;k=4;}
        else return 0;
        if(i+k>n)return 0;
        for(unsigned j=1;j<k;j++)if((p[i+j]&0xc0)!=0x80)return 0;
        if(k==3){unsigned cp=((c&15u)<<12)|((p[i+1]&63u)<<6)|(p[i+2]&63u);if(cp<0x800||(cp>=0xd800&&cp<=0xdfff))return 0;}
        if(k==4){unsigned cp=((c&7u)<<18)|((p[i+1]&63u)<<12)|((p[i+2]&63u)<<6)|(p[i+3]&63u);if(cp<0x10000||cp>0x10ffff)return 0;}
        i+=k;
    }
    return 1;
}
static void note_init(struct note *n){memset(n,0,sizeof(*n));}
static void note_free_data(struct note *n){if(n->data)vibe_free(n->data);n->data=0;n->len=n->cap=0;n->top_valid=0;}
static void note_reset_position(struct note *n){n->pos=n->mark=0;n->top=0;n->left=0;n->top_valid=0;}
static int note_reserve(struct note *n,unsigned need){
    if(need+1<=n->cap)return 0;
    if(need>NOTE_MAX)return -1;
    unsigned cap=n->cap?n->cap:256;
    while(cap<=need){if(cap>NOTE_MAX/2){cap=NOTE_MAX;break;}cap*=2;}
    if(cap<=need)cap=need+1;
    char *p=(char*)vibe_realloc(n->data,cap);
    if(!p)return -1;
    n->data=p;n->cap=cap;return 0;
}
static int note_assign(struct note *n,const char *s,unsigned len){
    if(len>NOTE_MAX||note_reserve(n,len))return -1;
    if(len&&s)memcpy(n->data,s,len);
    n->data[len]=0;n->len=len;n->modified=0;n->top_valid=0;return 0;
}
static unsigned note_start(const struct note *n,unsigned p){
    if(!n->data)return 0;
    while(p&&n->data[p-1]!='\n')p--;
    return p;
}
static unsigned note_end(const struct note *n,unsigned p){
    if(!n->data)return 0;
    while(p<n->len&&n->data[p]!='\n')p++;
    return p;
}
static unsigned note_row(const struct note *n,unsigned p){
    unsigned r=0;if(!n->data)return 0;
    for(unsigned i=0;i<p&&i<n->len;i++)if(n->data[i]=='\n')r++;
    return r;
}
static unsigned note_line(const struct note *n,unsigned row){
    unsigned p=0;if(!n->data)return 0;
    while(row&&p<n->len){if(n->data[p++]=='\n')row--;}
    return p;
}
static unsigned note_line_off(struct note *n,unsigned row){
    if(!n->data)return 0;
    if(row>note_row(n,n->len))return n->len;
    if(n->top_valid&&row==n->top_row)return n->top_off;
    if(n->top_valid&&row>n->top_row){
        unsigned p=n->top_off;
        for(unsigned r=n->top_row;r<row&&p<n->len;r++){
            while(p<n->len&&n->data[p]!='\n')p++;
            if(p<n->len)p++;
        }
        if(row==n->top){n->top_off=p;n->top_row=row;n->top_valid=1;}
        return p;
    }
    unsigned p=note_line(n,row);
    if(row==n->top){n->top_off=p;n->top_row=row;n->top_valid=1;}
    return p;
}
static unsigned note_col_in_line(const struct note *n,unsigned p){
    unsigned s=note_start(n,p),c=0;
    while(s<p){s=note_next_pos(n,s);c++;}
    return c;
}
static unsigned note_col(const struct note *n,unsigned p){return note_col_in_line(n,p);}
static unsigned note_at(struct note *n,unsigned row,unsigned col){
    unsigned p=note_line(n,row),end=note_end(n,p),c=0;
    while(p<end&&c<col){unsigned q=note_next_pos(n,p);if(q>end)break;p=q;c++;}
    return p;
}
static void note_sync_top(struct note *n,unsigned oldtop){
    if(!n->data)return;
    if(n->top==oldtop)return;
    if(n->top_valid&&n->top_row==oldtop&&n->top>oldtop){
        unsigned p=n->top_off;
        for(unsigned r=oldtop;r<n->top&&p<n->len;r++){
            while(p<n->len&&n->data[p]!='\n')p++;
            if(p<n->len)p++;
        }
        n->top_off=p;n->top_row=n->top;n->top_valid=1;return;
    }
    n->top_valid=0;
    if(n->top<=note_row(n,n->len)){n->top_off=note_line_off(n,n->top);n->top_row=n->top;n->top_valid=1;}
}
static void note_visible(struct note *n){
    unsigned row=note_row(n,n->pos),col=note_col_in_line(n,n->pos),old=n->top;
    if(row<n->top)n->top=row;else if(row-n->top>=NOTE_ROWS)n->top=row-NOTE_ROWS+1;
    if(col<n->left)n->left=col;else if(col-n->left>=NOTE_COLS)n->left=col-NOTE_COLS+1;
    if(n->top!=old)note_sync_top(n,old);
}
static void note_move(struct note *n,unsigned p,int select){n->pos=note_min(p,n->len);if(!select)n->mark=n->pos;note_visible(n);}
static int note_insert(struct note *n,const char *s,unsigned count){
    unsigned a=note_min(n->pos,n->mark),b=note_max(n->pos,n->mark);
    if(b>n->len)b=n->len;
    if(a>b)a=b;
    unsigned oldlen=n->len,newlen=oldlen-(b-a)+count;
    if(newlen>NOTE_MAX)return NOTE_FULL;
    if(note_reserve(n,newlen))return NOTE_FULL;
    if(!n->data)return NOTE_NONE;
    memmove(n->data+a+count,n->data+b,oldlen-b+1);
    if(count&&s)memcpy(n->data+a,s,count);
    n->len=newlen;n->pos=n->mark=a+count;
    if(count||b>a)n->modified=1;
    if(oldlen==0)n->top_valid=0;
    note_visible(n);return NOTE_DRAW;
}
static int note_erase(struct note *n,int back){
    if(!n->data)return NOTE_NONE;
    if(n->pos==n->mark){
        if(back){if(!n->pos)return NOTE_NONE;n->mark=note_prev_pos(n,n->pos);}
        else{if(n->pos==n->len)return NOTE_NONE;n->mark=note_next_pos(n,n->pos);}
    }
    return note_insert(n,"",0);
}
static void note_set_modified(struct note *n){n->modified=1;}
/* Linux evdev codes, as delivered by VibeMach's native VirtIO input ABI. */
static char note_ascii(unsigned key,unsigned shift,unsigned caps){
    static const char normal[128] = {
        [2]='1',[3]='2',[4]='3',[5]='4',[6]='5',[7]='6',[8]='7',[9]='8',[10]='9',[11]='0',[12]='-',[13]='=',
        [16]='q',[17]='w',[18]='e',[19]='r',[20]='t',[21]='y',[22]='u',[23]='i',[24]='o',[25]='p',[26]='[',[27]=']',
        [30]='a',[31]='s',[32]='d',[33]='f',[34]='g',[35]='h',[36]='j',[37]='k',[38]='l',[39]=';',[40]='\'',[41]='`',[43]='\\',
        [44]='z',[45]='x',[46]='c',[47]='v',[48]='b',[49]='n',[50]='m',[51]=',',[52]='.',[53]='/',[57]=' ',
        [86]='\\',[55]='*',[74]='-',[78]='+',[96]='\n',[98]='/'
    };
    static const char shifted[128] = {
        [2]='!',[3]='@',[4]='#',[5]='$',[6]='%',[7]='^',[8]='&',[9]='*',[10]='(',[11]=')',[12]='_',[13]='+',
        [26]='{',[27]='}',[39]=':',[40]='"',[41]='~',[43]='|',[86]='|',[51]='<',[52]='>',[53]='?'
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
    unsigned p=n->pos,row=note_row(n,p),col=note_col_in_line(n,p),target=p;
    switch(code){
    case 105:target=!k->shift&&n->pos!=n->mark?note_min(n->pos,n->mark):note_prev_pos(n,p);break;
    case 106:target=!k->shift&&n->pos!=n->mark?note_max(n->pos,n->mark):note_next_pos(n,p);break;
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
