/* SPDX-License-Identifier: GPL-3.0-only
 * Bounded DNS A-query codec. No trust of additional records, no TCP fallback.
 * DNS is not authenticated. Only answers on the validated CNAME chain count.
 */
#ifndef VM_DNS_WIRE_H
#define VM_DNS_WIRE_H
#include <stdint.h>
#include <stddef.h>
#define DNS_MAX 1200u
#define DNS_NAME 254u
#define DNS_ANS 24u
static unsigned dns_len(const char *s){unsigned n=0;while(s[n])n++;return n;}
static unsigned dns_u16(const uint8_t *p){return (unsigned)p[0]*256+p[1];}
static void dns_w16(uint8_t *p,unsigned n){p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}
static char dns_fold(char c){return c>='A'&&c<='Z'?(char)(c+32):c;}
static int dns_eq(const char *a,const char *b){while(*a&&dns_fold(*a)==dns_fold(*b)){a++;b++;}return dns_fold(*a)==dns_fold(*b);}
static int dns_valid_char(char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_';}
static int dns_query(uint8_t *p,unsigned cap,unsigned id,const char *name){unsigned n=dns_len(name);if(!n||n>253||cap<17)return -22;for(unsigned i=0;i<12;i++)p[i]=0;dns_w16(p,id);p[2]=1;p[5]=1;unsigned at=12,off=0;while(off<n){unsigned start=off;while(off<n&&name[off]!='.'){if(!dns_valid_char(name[off]))return -22;off++;}unsigned len=off-start;if(!len||len>63||at+1+len+5>cap)return -22;p[at++]=(uint8_t)len;for(unsigned j=start;j<off;j++)p[at++]=(uint8_t)name[j];if(off<n)off++;if(off==n&&name[n-1]=='.')return -22;}p[at++]=0;dns_w16(p+at,1);dns_w16(p+at+2,1);return (int)(at+4);}
/* Parse a possibly compressed name. Pointer targets must move backwards;
 * this disallows cycles and out-of-bounds forward references. */
static int dns_decode(const uint8_t *p,unsigned size,unsigned *cursor,char out[DNS_NAME]){unsigned at=*cursor,stop=0,k=0;for(unsigned hops=0;hops<128;hops++){if(at>=size)return -74;unsigned n=p[at++];if(!n){if(!stop)stop=at;out[k]=0;*cursor=stop;return 0;}if((n&0xc0)==0xc0){if(at>=size)return -74;unsigned target=((n&63)<<8)|p[at++];if(target>=at-2||target<12)return -74;if(!stop)stop=at;at=target;continue;}if(n>63||at+n>size||k+(k!=0)+n>=DNS_NAME)return -74;if(k)out[k++]='.';for(unsigned i=0;i<n;i++){char c=(char)p[at++];if(!dns_valid_char(c))return -74;out[k++]=c;}}return -74;}
struct dns_rr {unsigned owner,at,len,type;};
static int dns_answer(const uint8_t *p,unsigned n,unsigned id,const char *host,uint32_t *addresses,unsigned cap){if(!host||dns_len(host)>=DNS_NAME||!addresses||!cap||n<12||n>DNS_MAX||dns_u16(p)!=id||!(p[2]&0x80)||(p[2]&0x78)||dns_u16(p+4)!=1)return -74;if(p[2]&2)return -90;if(p[3]&15)return (p[3]&15)==3?-2:-5;unsigned count=dns_u16(p+6);if(count>DNS_ANS)return -7;unsigned at=12;char name[DNS_NAME],wanted[DNS_NAME];if(dns_decode(p,n,&at,name)||!dns_eq(name,host)||at+4>n||dns_u16(p+at)!=1||dns_u16(p+at+2)!=1)return -74;at+=4;struct dns_rr rr[DNS_ANS];unsigned k=0;for(unsigned i=0;i<count;i++){unsigned owner=at;if(dns_decode(p,n,&at,name)||at+10>n)return -74;unsigned type=dns_u16(p+at),cls=dns_u16(p+at+2),len=dns_u16(p+at+8);at+=10;if(at+len>n)return -74;if(cls==1&&(type==1||type==5))rr[k++]=(struct dns_rr){owner,at,len,type};at+=len;}for(unsigned j=0;j<=dns_len(host);j++)wanted[j]=host[j];for(unsigned hop=0;hop<=8;hop++){unsigned results=0,alias=0;char target[DNS_NAME];for(unsigned i=0;i<k;i++){unsigned pos=rr[i].owner;if(dns_decode(p,n,&pos,name)||!dns_eq(name,wanted))continue;if(rr[i].type==1){if(rr[i].len!=4)return -74;const uint8_t *a=p+rr[i].at;uint32_t v=(uint32_t)a[0]<<24|(uint32_t)a[1]<<16|(uint32_t)a[2]<<8|a[3];if(results<cap)addresses[results++]=v;}else{pos=rr[i].at;char next[DNS_NAME];if(dns_decode(p,n,&pos,next)||pos!=rr[i].at+rr[i].len||!next[0])return -74;if(alias&&!dns_eq(target,next))return -74;for(unsigned j=0;j<=dns_len(next);j++)target[j]=next[j];alias=1;}}if(results)return alias?-74:(int)results;if(!alias)return -2;if(dns_eq(wanted,target))return -74;for(unsigned j=0;j<=dns_len(target);j++)wanted[j]=target[j];}return -74;}
#endif
