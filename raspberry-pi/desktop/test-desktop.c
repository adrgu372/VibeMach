#include "desktop.c"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int vibe_errno,pi_graphical=1,pi_disk_ok=1,pi_usb_ok=1,pi_wifi_attempted,pi_net_busy;
int pi_cache_active=1,pi_wifi_last_rc;unsigned pi_perf_input_us,pi_perf_draw_us,pi_perf_pixels,pi_perf_net_us;
unsigned pi_perf_draw_peak_us,pi_perf_input_peak_us,pi_perf_net_peak_us;
uint32_t hal_get_time_us(void){static uint32_t us;return ++us;}int pi_gpu_ready(void){return 1;}
static uint32_t fb[MAX_SCREEN_WIDTH*MAX_SCREEN_HEIGHT],ref[MAX_SCREEN_WIDTH*MAX_SCREEN_HEIGHT];static char storage[8193]="Salut!";static unsigned pos;static int connected,ssh_on;
uint64_t hal_timer_get_ticks(void){return 12345;}
int vibe_snprintf(char *b,size_t n,const char *f,...){va_list v;va_start(v,f);int rc=vsnprintf(b,n,f,v);va_end(v);return rc;}
int vibe_printf(const char *f,...){(void)f;return 0;}
int vibe_display_open(struct vm_display_info *d){*d=(struct vm_display_info){(unsigned)screen_w,(unsigned)screen_h,(unsigned)screen_w*4,VM_PIX_XRGB8888};return 0;}
int vibe_display_close(void){return 0;}int vibe_display_present(void){return 0;}
int vibe_display_blit(const struct vm_display_blit *b){assert(b->x+b->width<=(unsigned)screen_w&&b->y+b->height<=(unsigned)screen_h&&b->width*b->height*4<=65536);for(unsigned y=0;y<b->height;y++)memcpy(fb+(b->y+y)*screen_w+b->x,(const void *)(uintptr_t)(b->pixels+y*b->stride),4*b->width);return 0;}
int vibe_input_read(struct vm_input_event *e){(void)e;return -1;}int vibe_nanosleep(uint64_t n){(void)n;return 0;}
int vibe_lstat(const char *p,struct vm_stat *s){memset(s,0,sizeof(*s));if(!strcmp(p,"/disk/notepad.txt")){s->inode=2;s->mode=0100000;s->size=strlen(storage);return 0;}if(!strcmp(p,"/disk")){s->inode=1;s->mode=0040000;return 0;}vibe_errno=2;return -1;}
int vibe_stat(const char *p,struct vm_stat *s){return vibe_lstat(p,s);}long vibe_open(const char *p,unsigned f){(void)p;(void)f;pos=0;return 3;}long vibe_close(unsigned f){(void)f;return 0;}long vibe_read(unsigned f,void *b,size_t n){(void)f;size_t left=strlen(storage)-pos;if(n>left)n=left;memcpy(b,storage+pos,n);pos+=(unsigned)n;return n;}
int pi_wifi_init(void){pi_wifi_attempted=1;return 0;}void pi_net_service(void){}void pi_input_reset(void){}int pi_ssh_enable(void){ssh_on=connected;return ssh_on?0:-1;}void pi_ssh_disable(void){ssh_on=0;}int pi_ssh_state(void){return ssh_on;}
int pi_command(const char *s,char *b,unsigned n,int r){(void)r;snprintf(b,n,"reply: %s\n",s);return 0;}
long desktop_native(unsigned n,uint64_t a,uint64_t b,uint64_t c){if(n==45){if(pos++)return 0;memcpy((void *)(uintptr_t)b,"notepad.txt",11);return 11;}if(n==52||n==58){assert(c<=8192);memcpy(storage,(void *)(uintptr_t)b,c);storage[c]=0;return 0;}if(n==VM_SYS_WIFI_STATUS){if(!pi_wifi_attempted)return -19;struct vm_wifi_status *s=(void *)(uintptr_t)a;memset(s,0,sizeof(*s));s->state=connected?VM_WIFI_CONNECTED:VM_WIFI_IDLE;s->address=connected?0xc0a80123:0;return 0;}if(n==VM_SYS_WIFI_SCAN){struct vm_wifi_scan *s=(void *)(uintptr_t)a;s->count=1;strcpy(s->aps[0].ssid,"Test AP");return 0;}if(n==VM_SYS_WIFI_CONNECT){struct vm_wifi_join *j=(void *)(uintptr_t)a;assert(!strcmp(j->ssid,"Test AP")&&!strcmp(j->passphrase,"12345678"));connected=1;return 0;}if(n==VM_SYS_WIFI_DISCONNECT){connected=0;return 0;}return -38;}
static void check(void){assert(!draw_pending());memcpy(ref,fb,sizeof(fb));assert(!compose_damage(screen_rect()));assert(!memcmp(ref,fb,sizeof(fb)));}
int main(int argc,char **argv){if(argc>1&&!strcmp(argv[1],"720")){screen_w=1280;screen_h=720;}mx=screen_w/2;my=screen_h/2;init_desktop();assert(doc.len==6&&focused_window==NOTES);check();handle_key(107,1);handle_key(30,1);handle_key(29,1);handle_key(31,1);handle_key(29,0);assert(!strcmp(storage,"Salut!a")&&!doc.modified);assert(!note_load(note_path));open_window(FILES);assert(file_count==1);check();open_window(NETWORK);pi_wifi_init();wifi_status_refresh();check();wifi_status_refresh();assert(!dirty_n);wifi_scan_now();assert(scan.count==1);wifi_choose(0);strcpy(join.passphrase,"12345678");wifi_connect_now();assert(connected&&!join.passphrase[0]&&wlan.address);assert(!pi_ssh_enable());check();wifi_disconnect_now();assert(!connected);open_window(TERM);strcpy(term_line,"help");term_in=4;term_submit();assert(strstr(term_log,"reply: help"));check();mouse_move(210,160);check();
  /* Distant cursor rectangles cannot become a full-screen bounding box. */
  assert(!dirty_n);add_damage(10,10,16,16);add_damage(screen_w-20,screen_h-20,16,16);assert(dirty_n==2);check();
  /* Move, maximize, restore, minimize and refocus; compare every pixel. */
  open_window(NETWORK);check();window_t *w=&windows[NETWORK];mouse_move(w->x+100,w->y+12);check();pressed=1;mouse_down();mouse_move(mx+100,my+20);pressed=0;drag=-1;check();maximize(NETWORK);check();maximize(NETWORK);check();minimize(NETWORK);check();open_window(NETWORK);check();close_window(NETWORK);check();
  printf("%d x %d: ",screen_w,screen_h);puts("Pi desktop PASS: mocked note save/reopen, file enumeration, WLAN scan/join/leave, terminal, partial/full pixel identity");return 0;}
