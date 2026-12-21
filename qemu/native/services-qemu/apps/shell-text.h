/* SPDX-License-Identifier: GPL-3.0-only
 * Bounded, sequential native text pipelines. No external process pipes here;
 * all filters work on at most 16 KiB, and overflow is an error, never truncation. */
#ifndef VM_SHELL_TEXT_H
#define VM_SHELL_TEXT_H
#include "argv.h"
#define ST_CAP 16384u
#define ST_STAGES 4u
#define ST_ARGS 16u
struct st_buffer { unsigned n; char data[ST_CAP]; };
typedef int (*st_load_fn)(const char *, struct st_buffer *);
static int st_eq(const char *a,const char *b){while(*a&&*a==*b){a++;b++;}return *a==*b;}
static unsigned st_len(const char *s){unsigned n=0;while(s[n])n++;return n;}
static int st_space(char c){return c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\v'||c=='\f';}
static int st_add(struct st_buffer *b,const char *p,unsigned n){if(n>ST_CAP-b->n)return -27;for(unsigned i=0;i<n;i++)b->data[b->n++]=p[i];return 0;}
static int st_number(struct st_buffer *b,unsigned n){char s[12];unsigned k=0;do{s[k++]=(char)('0'+n%10);n/=10;}while(n);while(k)if(st_add(b,s+--k,1))return -27;return 0;}
static int st_uint(const char *s,unsigned *out){unsigned v=0;if(!*s)return -22;while(*s){if(*s<'0'||*s>'9'||v>(ST_CAP-(unsigned)(*s-'0'))/10)return -22;v=v*10+(unsigned)(*s++-'0');}*out=v;return 0;}
static unsigned st_end(const struct st_buffer *b,unsigned start){while(start<b->n&&b->data[start]!='\n')start++;return start+(start<b->n);}
static unsigned st_lines(const struct st_buffer *b){unsigned n=0;for(unsigned i=0;i<b->n;i++)n+=b->data[i]=='\n';return n+(b->n&&b->data[b->n-1]!='\n');}
static char st_fold(char c,int ignore){return ignore&&c>='A'&&c<='Z'?(char)(c+32):c;}
static int st_match(const char *p,unsigned n,const char *pat,int ignore){unsigned m=st_len(pat);if(m>n)return 0;for(unsigned i=0;i<=n-m;i++){unsigned j=0;while(j<m&&st_fold(p[i+j],ignore)==st_fold(pat[j],ignore))j++;if(j==m)return 1;}return 0;}
/* Count unquoted pipes, splitting only when requested. Quoted and escaped
 * pipes are data. Backslash outside single quotes escapes exactly one byte. */
static int st_split(char *s,char **parts,int mutate){unsigned n=1;char q=0;parts[0]=s;for(char *p=s;*p;p++){if(*p=='\\'&&q!='\''){if(!p[1])return -22;p++;continue;}if(*p=='\''||*p=='"'){if(!q)q=*p;else if(q==*p)q=0;continue;}if(*p=='|'&&!q){if(n==ST_STAGES)return -7;if(mutate)*p=0;parts[n++]=p+1;}}return q?-22:(int)n;}
/* Literal ASCII sets with inclusive ranges (a-z), no locale classes. */
static int st_charset(const char *p,unsigned char out[256]){unsigned n=0;while(*p){unsigned a=(unsigned char)*p++;if(*p=='-'&&p[1]){p++;unsigned z=(unsigned char)*p++;if(z<a||z-a+1>256-n)return -22;for(unsigned j=a;j<=z;j++)out[n++]=(unsigned char)j;}else{if(n==256)return -7;out[n++]=(unsigned char)a;}}return n?(int)n:-22;}
static int st_stage(char *line,struct st_buffer *in,struct st_buffer *out,int piped,st_load_fn load){char *a[ST_ARGS];int ac=vm_split_words(line,a,ST_ARGS);if(ac<=0)return ac?ac:-22;out->n=0;int k=1;
 if(st_eq(a[0],"echo")){if(piped)return -22;for(;k<ac;k++){if(k>1&&st_add(out," ",1))return -27;if(st_add(out,a[k],st_len(a[k])))return -27;}return st_add(out,"\n",1);}
 if(st_eq(a[0],"cat")){if(piped){if(ac!=1)return -22;return st_add(out,in->data,in->n);}if(ac!=2)return -22;return load(a[1],out);}
 if(st_eq(a[0],"grep")){unsigned flags=0;while(k<ac&&a[k][0]=='-'&&a[k][1]){if(st_eq(a[k],"--")){k++;break;}for(char *c=a[k]+1;*c;c++){if(*c=='i')flags|=1;else if(*c=='n')flags|=2;else if(*c=='v')flags|=4;else if(*c=='c')flags|=8;else if(*c!='F')return -22;}k++;}if(k==ac)return -22;const char *pat=a[k++];if(!piped){if(k+1!=ac)return -22;in->n=0;int r=load(a[k++],in);if(r)return r;}if(k!=ac)return -22;unsigned count=0,line_no=0;for(unsigned i=0;i<in->n;){unsigned end=st_end(in,i);unsigned text=end-i-(in->data[end-1]=='\n');line_no++;int match=st_match(in->data+i,text,pat,flags&1);if(match!=!!(flags&4)){count++;if(!(flags&8)){if((flags&2)&&(st_number(out,line_no)||st_add(out,":",1)))return -27;if(st_add(out,in->data+i,end-i))return -27;if(in->data[end-1]!='\n'&&st_add(out,"\n",1))return -27;}}i=end;}if(flags&8)return st_number(out,count)||st_add(out,"\n",1)?-27:0;return 0;}
 if(st_eq(a[0],"sort")||st_eq(a[0],"uniq")){
    int sort=st_eq(a[0],"sort"),reverse=0,unique=0;
    if(k<ac&&a[k][0]=='-'){for(char *c=a[k++]+1;*c;c++){if(*c=='r'&&sort)reverse=1;else if(*c=='u'&&sort)unique=1;else return -22;}}
    if(!piped){if(k+1!=ac)return -22;in->n=0;int r=load(a[k++],in);if(r)return r;}if(k!=ac)return -22;
    /* At most 512 lines, with offsets rather than duplicate text buffers. */
    unsigned starts[512],ends[512],count=0;for(unsigned at=0;at<in->n;){if(count==512)return -7;starts[count]=at;at=st_end(in,at);ends[count++]=at;}
    if(sort){for(unsigned i=1;i<count;i++){unsigned a0=starts[i],b0=ends[i],j=i;while(j){unsigned x=starts[j-1],xe=ends[j-1],y=a0,ye=b0;if(xe>x&&in->data[xe-1]=='\n')xe--;if(ye>y&&in->data[ye-1]=='\n')ye--;while(x<xe&&y<ye&&in->data[x]==in->data[y]){x++;y++;}int cmp=x==xe?(y==ye?0:-1):y==ye?1:(unsigned char)in->data[x]-(unsigned char)in->data[y];if(reverse?cmp>=0:cmp<=0)break;starts[j]=starts[j-1];ends[j]=ends[j-1];j--;}starts[j]=a0;ends[j]=b0;}}
    for(unsigned i=0;i<count;i++){unsigned n=ends[i]-starts[i];if(n&&in->data[ends[i]-1]=='\n')n--;if((unique||!sort)&&i){unsigned m=ends[i-1]-starts[i-1];if(m&&in->data[ends[i-1]-1]=='\n')m--;if(m==n){unsigned z=0;while(z<n&&in->data[starts[i]+z]==in->data[starts[i-1]+z])z++;if(z==n)continue;}}if(st_add(out,in->data+starts[i],n)||st_add(out,"\n",1))return -27;}return 0;
 }
 if(st_eq(a[0],"tr")){int del=k<ac&&st_eq(a[k],"-d");if(del)k++;unsigned char set[256],to[256];if(k>=ac)return -22;int n=st_charset(a[k++],set),m=0;if(n<0)return n;if(!del){if(k>=ac)return -22;m=st_charset(a[k++],to);if(m<0)return m;}if(!piped){if(k+1!=ac)return -22;in->n=0;int r=load(a[k++],in);if(r)return r;}if(k!=ac)return -22;for(unsigned i=0;i<in->n;i++){unsigned char c=(unsigned char)in->data[i];int j=0;while(j<n&&set[j]!=c)j++;if(j<n){if(del)continue;c=to[j<m?j:m-1];}char v=(char)c;if(st_add(out,&v,1))return -27;}return 0;}
 if(st_eq(a[0],"cut")){unsigned field=0;char delim='\t';int characters=0;unsigned first=0,last=0;while(k<ac&&a[k][0]=='-'){if(st_eq(a[k],"-d")){if(++k>=ac||st_len(a[k])!=1)return -22;delim=a[k++][0];}else if(st_eq(a[k],"-f")){if(++k>=ac||st_uint(a[k++],&field)||!field)return -22;}else if(st_eq(a[k],"-c")){if(++k>=ac)return -22;char *range=a[k++],*dash=range;while(*dash&&*dash!='-')dash++;if(*dash){*dash++=0;if(st_uint(dash,&last)||!last)return -22;}if(st_uint(range,&first)||!first)return -22;if(!last)last=first;if(last<first)return -22;characters=1;}else return -22;}if((characters&&field)||(!characters&&!field))return -22;if(!piped){if(k+1!=ac)return -22;in->n=0;int r=load(a[k++],in);if(r)return r;}if(k!=ac)return -22;for(unsigned i=0;i<in->n;){unsigned end=st_end(in,i),stop=end-(in->data[end-1]=='\n');if(characters){unsigned n=stop-i,start=first-1,finish=last<n?last:n;if(start<finish&&st_add(out,in->data+i+start,finish-start))return -27;}else{unsigned has=0;for(unsigned j=i;j<stop;j++)has|=in->data[j]==delim;if(!has){if(st_add(out,in->data+i,stop-i))return -27;}else{unsigned f=1,start=i;for(unsigned j=i;j<=stop;j++)if(j==stop||in->data[j]==delim){if(f==field){if(st_add(out,in->data+start,j-start))return -27;break;}f++;start=j+1;}}}if(st_add(out,"\n",1))return -27;i=end;}return 0;}
 int head=st_eq(a[0],"head"),tail=st_eq(a[0],"tail"),wc=st_eq(a[0],"wc");if(!head&&!tail&&!wc)return -38;unsigned limit=10,flags=0;if(head||tail){if(k<ac&&st_eq(a[k],"-n")){k++;if(k==ac||st_uint(a[k++],&limit))return -22;}}else{while(k<ac&&a[k][0]=='-'&&a[k][1]){if(st_eq(a[k],"--")){k++;break;}for(char *c=a[k]+1;*c;c++){if(*c=='l')flags|=1;else if(*c=='w')flags|=2;else if(*c=='c')flags|=4;else return -22;}k++;}if(!flags)flags=7;}
 if(!piped){if(k+1!=ac)return -22;in->n=0;int r=load(a[k++],in);if(r)return r;}if(k!=ac)return -22;
 if(head||tail){unsigned lines=st_lines(in),n=0,pos=0,skip=tail?(lines>limit?lines-limit:0):limit;while(pos<in->n&&n<skip){pos=st_end(in,pos);n++;}return head?st_add(out,in->data,pos):st_add(out,in->data+pos,in->n-pos);}
 unsigned words=0,newlines=0;int word=0;for(unsigned i=0;i<in->n;i++){int nonspace=!st_space(in->data[i]);words+=nonspace&&!word;word=nonspace;newlines+=in->data[i]=='\n';}unsigned values[]={newlines,words,in->n};for(unsigned bit=0;bit<3;bit++)if(flags&(1u<<bit)){if(out->n&&st_add(out," ",1))return -27;if(st_number(out,values[bit]))return -27;}return st_add(out,"\n",1);
}
static int st_run(char *line,struct st_buffer buffers[2],struct st_buffer **output,st_load_fn load){char *parts[ST_STAGES];int n=st_split(line,parts,1);if(n<0)return n;buffers[0].n=buffers[1].n=0;for(int i=0;i<n;i++){struct st_buffer *in=&buffers[i%2],*out=&buffers[(i+1)%2];int r=st_stage(parts[i],in,out,i!=0,load);if(r)return r;}*output=&buffers[n%2];return 0;}
#endif
