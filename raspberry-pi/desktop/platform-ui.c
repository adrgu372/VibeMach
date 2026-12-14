#include "pi.h"
#include "platform.h"
#include "hal/hal.h"
#include "fat32.h"
#include "cyw43.h"
#include "net.h"
#include "vibe/libc.h"
#include "wifi_abi.h"
#include "string.h"
int vibe_errno;
static int fail(int n){vibe_errno=n;return -1;}
/* Only expose data directory, never firmware, boot image or SSH secrets. */
static int data_path(const char *p,char out[80]){size_t n=strlen(p);if(n>=64)return -1;if(!strcmp(p,"/")){strcpy(out,"/");return 0;}if(strncmp(p,"/disk",5)||(p[5]&&p[5]!='/'))return -1;const char *q=p+5;for(const char *s=q;*s;){if(*s++!='/')return -1;const char *b=s;while(*s&&*s!='/'){unsigned c=(unsigned char)*s;if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'||c==' '))return -1;s++;}if(s==b||*b=='.'||s[-1]=='.'||s[-1]==' ')return -1;}strcpy(out,"/VIBEDATA");strcat(out,q);return 0;}
static struct {int used,dir;char path[80];unsigned pos,count;char entries[64][64];} fd;
static void dir_entry(const char *name,int dir,uint32_t sz,void *ctx){(void)dir;(void)sz;(void)ctx;size_t n=strlen(name);if(n&&n<64&&fd.count<64&&name[0]!='.'){char path[80],vpath[64];const char *base=fd.path+9;if(strlen(base)+n+7>=64)return;strcpy(vpath,"/disk");strcat(vpath,base);strcat(vpath,"/");strcat(vpath,name);if(data_path(vpath,path))return;strcpy(fd.entries[fd.count++],name);}}
int vibe_lstat(const char *p,struct vm_stat *st){char path[80];if(data_path(p,path))return fail(13);memset(st,0,sizeof(*st));if(!strcmp(p,"/")||!strcmp(p,"/disk")){st->mode=0040000;st->inode=1;return 0;}if(!pi_disk_ok)return fail(19);int d=fat32_is_dir(path);if(d<0)return fail(2);st->mode=d?0040000:0100000;uint64_t id=5381;for(const char *s=p;*s;s++)id=id*33+(unsigned char)*s;st->inode=id;if(!d){int n=fat32_file_size(path);if(n<0)return fail(5);st->size=(unsigned)n;}return 0;}
int vibe_stat(const char *p,struct vm_stat *st){return vibe_lstat(p,st);}
long vibe_open(const char *p,unsigned flags){struct vm_stat st;if(flags!=VM_O_READ)return fail(30);if(fd.used)return fail(16);if(vibe_lstat(p,&st))return -1;memset(&fd,0,sizeof(fd));if(data_path(p,fd.path))return fail(13);fd.dir=(st.mode&0170000)==0040000;if(fd.dir){if(!strcmp(p,"/")){strcpy(fd.entries[0],"disk");fd.count=1;}else if(!pi_disk_ok)return fail(19);else if(fat32_list_dir(fd.path,dir_entry,0))return fail(5);}fd.used=1;return 3;}
long vibe_close(unsigned f){if(f!=3||!fd.used)return fail(9);fd.used=0;return 0;}
long vibe_read(unsigned f,void *buf,size_t n){if(f!=3||!fd.used||fd.dir)return fail(9);int len=fat32_file_size(fd.path);if(len<0)return fail(5);if(fd.pos>=(unsigned)len)return 0;if(n>(unsigned)len-fd.pos)n=(unsigned)len-fd.pos;int r=fat32_read_file_offset(fd.path,buf,n,fd.pos);if(r<0)return fail(5);fd.pos+=(unsigned)r;return r;}
long vibe_write(unsigned f,const void *p,size_t n){if(f!=1&&f!=2)return fail(9);const char *b=p;for(size_t i=0;i<n;i++)pi_putc(b[i]);return (long)n;}
int vibe_clock_get(unsigned which,struct vm_time *t){if(which!=VM_CLOCK_MONOTONIC)return fail(19);uint64_t ticks=hal_timer_get_ticks();t->seconds=ticks/100;t->nanoseconds=ticks%100*10000000ull;return 0;}
int vibe_nanosleep(uint64_t ns){unsigned ms=(unsigned)(ns/1000000);sleep_ms(ms?ms:1);return 0;}
int vibe_display_open(struct vm_display_info *d){if(!pi_fb||!((pi_w==1280&&pi_h==720)||(pi_w==1920&&pi_h==1080))||pi_screen_set_offset(0))return fail(19);pi_graphical=1;*d=(struct vm_display_info){pi_w,pi_h,pi_pitch*4,VM_PIX_XRGB8888};return 0;}
int vibe_display_blit(const struct vm_display_blit *b){if(!pi_graphical||!b||!b->pixels||!b->width||!b->height||b->x>=pi_w||b->y>=pi_h||b->width>pi_w-b->x||b->height>pi_h-b->y||b->stride<b->width*4||b->stride%4)return fail(22);const uint32_t *p=(const void *)(uintptr_t)b->pixels;for(unsigned y=0;y<b->height;y++){uint32_t *d=pi_fb+(size_t)(b->y+y)*pi_pitch+b->x;const uint32_t *s=p+(size_t)y*(b->stride/4);unsigned x=0;for(;x+8<=b->width;x+=8){d[x]=s[x];d[x+1]=s[x+1];d[x+2]=s[x+2];d[x+3]=s[x+3];d[x+4]=s[x+4];d[x+5]=s[x+5];d[x+6]=s[x+6];d[x+7]=s[x+7];}for(;x<b->width;x++)d[x]=s[x];}return 0;}
int vibe_display_present(void){asm volatile("dsb sy":::"memory");return 0;}
int vibe_display_close(void){pi_graphical=0;pi_screen_set_offset(0);for(unsigned y=0;y<pi_vh;y++)for(unsigned x=0;x<pi_pitch;x++)pi_fb[(size_t)y*pi_pitch+x]=0xff14263a;pi_screen_clean(pi_fb,(size_t)pi_pitch*pi_vh*4);pi_screen_start();return 0;}
/* USB HID reports -> same input ABI as the already-tested compositor. */
static struct vm_input_event events[128];static unsigned head,tail,drops;static uint8_t old[8],buttons;static unsigned last_key;static uint64_t repeat_at;
static const uint8_t hid[104]={ [4]=30,[5]=48,[6]=46,[7]=32,[8]=18,[9]=33,[10]=34,[11]=35,[12]=23,[13]=36,[14]=37,[15]=38,[16]=50,[17]=49,[18]=24,[19]=25,[20]=16,[21]=19,[22]=31,[23]=20,[24]=22,[25]=47,[26]=17,[27]=45,[28]=21,[29]=44,[30]=2,[31]=3,[32]=4,[33]=5,[34]=6,[35]=7,[36]=8,[37]=9,[38]=10,[39]=11,[40]=28,[41]=1,[42]=14,[43]=15,[44]=57,[45]=12,[46]=13,[47]=26,[48]=27,[49]=43,[51]=39,[52]=40,[53]=41,[54]=51,[55]=52,[56]=53,[57]=58,[58]=59,[59]=60,[60]=61,[61]=62,[62]=63,[63]=64,[64]=65,[65]=66,[66]=67,[67]=68,[68]=87,[69]=88,[73]=110,[74]=102,[75]=104,[76]=111,[77]=107,[78]=109,[79]=106,[80]=105,[81]=108,[82]=103,[88]=96};
static void ev(unsigned type,unsigned code,int value){unsigned next=(head+1)%128;if(next==tail){drops++;return;}events[head]=(struct vm_input_event){type,code,value};head=next;}
static int has(const uint8_t *b,unsigned k){for(unsigned j=2;j<8;j++)if(b[j]==k)return 1;return 0;}
void pi_input_reset(void){head=tail=0;memset(old,0,sizeof(old));buttons=0;last_key=0;repeat_at=0;}
static void keyboard(uint8_t b[8]){for(unsigned i=2;i<8;i++)if(b[i]&&b[i]<4)return;static const unsigned mods[]={29,42,56,125,97,54,100,126};for(unsigned i=0;i<8;i++)if((old[0]^b[0])&(1u<<i))ev(VM_EV_KEY,mods[i],!!(b[0]&(1u<<i)));for(unsigned i=2;i<8;i++){unsigned k=old[i];if(k>=4&&k<sizeof(hid)&&hid[k]&&!has(b,k)){ev(VM_EV_KEY,hid[k],0);if(last_key==k)last_key=0;}}for(unsigned i=2;i<8;i++){unsigned k=b[i];if(k>=4&&k<sizeof(hid)&&hid[k]&&!has(old,k)){ev(VM_EV_KEY,hid[k],1);last_key=(k==57||k==41||k==40||(k>=58&&k<=69))?0:k;repeat_at=hal_timer_get_ticks()+45;}}memcpy(old,b,8);}
static void pump_input(void){if(!pi_usb_ok)return;pi_usb_poll();uint8_t b[8]={0};for(unsigned i=0;i<8;i++){int n=hal_usb_keyboard_poll(b,8);if(n!=8){if(n<0){memset(b,0,8);keyboard(b);}break;}keyboard(b);}if(last_key&&hal_timer_get_ticks()>=repeat_at){ev(VM_EV_KEY,hid[last_key],2);repeat_at=hal_timer_get_ticks()+4;}for(unsigned i=0;i<8;i++){int n=hal_usb_mouse_poll(b,8);if(n<3){if(n<0&&buttons){ev(VM_EV_KEY,272,0);buttons=0;}break;}if((int8_t)b[1])ev(VM_EV_REL,0,(int8_t)b[1]);if((int8_t)b[2])ev(VM_EV_REL,1,(int8_t)b[2]);if((buttons^b[0])&1)ev(VM_EV_KEY,272,!!(b[0]&1));buttons=b[0];}}
int vibe_input_info(struct vm_input_info *s){*s=(struct vm_input_info){pi_usb_ok?2u:0u,drops};return 0;}
int vibe_input_read(struct vm_input_event *e){if(head==tail)pump_input();if(head==tail)return fail(11);*e=events[tail];tail=(tail+1)%128;return 0;}
long desktop_native(unsigned n,uint64_t a,uint64_t b,uint64_t c){
 if(n==45){if(a!=3||!fd.used||!fd.dir)return -9;if(fd.pos>=fd.count)return 0;const char *s=fd.entries[fd.pos++];size_t len=strlen(s);if(len>c)return -22;memcpy((void *)(uintptr_t)b,s,len);return (long)len;}
 if(n==52||n==58){char path[80];if(!pi_disk_ok||data_path((const char *)(uintptr_t)a,path)||strncmp(path,"/VIBEDATA/",10)||c>8192)return -30;size_t k=strlen(path);if(k<5||strcasecmp(path+k-4,".txt"))return -13;int r=fat32_write_file(path,(const void *)(uintptr_t)b,(size_t)c);return r==(int)c?0:-5;}
 if(n==VM_SYS_WIFI_STATUS){struct vm_wifi_status *s=(void *)(uintptr_t)a;memset(s,0,sizeof(*s));if(!cyw43_available())return -19;s->state=cyw43_link_state();s->address=net_get_ip();cyw43_cached_ssid(s->ssid);return 0;}
 if(n==VM_SYS_WIFI_SCAN){if(pi_net_busy||!cyw43_available())return -19;struct vm_wifi_scan *s=(void *)(uintptr_t)a;wifi_scan_result_t ap[VM_WIFI_SCAN_MAX];memset(s,0,sizeof(*s));pi_net_busy=1;int r=cyw43_scan(ap,VM_WIFI_SCAN_MAX);pi_net_busy=0;if(r<0)return -5;if(r>VM_WIFI_SCAN_MAX)r=VM_WIFI_SCAN_MAX;s->count=r;for(int j=0;j<r;j++){memcpy(s->aps[j].ssid,ap[j].ssid,33);memcpy(s->aps[j].bssid,ap[j].bssid,6);s->aps[j].rssi=ap[j].rssi;s->aps[j].channel=ap[j].channel;s->aps[j].auth=ap[j].auth;}return 0;}
 if(n==VM_SYS_WIFI_CONNECT){struct vm_wifi_join *j=(void *)(uintptr_t)a;return pi_wifi_join(j->ssid,j->passphrase[0]?j->passphrase:0)?-5:0;}
 if(n==VM_SYS_WIFI_DISCONNECT)return pi_wifi_leave()?-5:0;
 return -38;
}
