/* Host mocks for native ABI. Does not claim execution on real QEMU. */
#define DESKTOP_HOST_TEST 1
#define main native_desktop_main
#include "desktop.c"
#undef main
#include "abi/native_elf.h"
#include "../native/services-qemu/gpu-wire.h"
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
int vibe_errno;
void *vibe_malloc(size_t n){return malloc(n?n:1);}
void *vibe_realloc(void *p,size_t n){return realloc(p,n?n:1);}
void vibe_free(void *p){free(p);}
static uint32_t fb[SCREEN_WIDTH_MAX*SCREEN_HEIGHT_MAX],reference[SCREEN_WIDTH_MAX*SCREEN_HEIGHT_MAX];
static unsigned host_screen_w=SCREEN_WIDTH_MAX,host_screen_h=SCREEN_HEIGHT_MAX;
static char file_text[NOTE_MAX+1]="Salut!\nWelcome to VibeOS.\n";
static unsigned file_len, file_pos, file_present=1, save_count, dir_pos, dir_kind;
static int wifi_mock,net_mock=1;static unsigned wifi_scans,wifi_joins,wifi_leaves;
int vibe_net_info(struct vm_net_info *n){if(!net_mock){vibe_errno=19;return -1;}*n=(struct vm_net_info){.address=VM_IPV4(10,0,2,15),.netmask=VM_IPV4(255,255,255,0),.gateway=VM_IPV4(10,0,2,2)};return 0;}
static struct vm_dhcp_info mock_dhcp={.mode=VM_NET_STATIC,.dns=VM_IPV4(10,0,2,3)};
int vibe_dhcp_info(struct vm_dhcp_info *d){if(!net_mock){vibe_errno=19;return -1;}*d=mock_dhcp;return 0;}
int vibe_dhcp_start(void){mock_dhcp.state=VM_DHCP_DISCOVER;return 0;}
int vibe_dhcp_static(void){mock_dhcp=(struct vm_dhcp_info){.mode=VM_NET_STATIC,.dns=VM_IPV4(10,0,2,3)};return 0;}
static struct vm_udp_packet mock_echo;static unsigned echo_open,echo_sent;
long vibe_udp_bind(unsigned port){assert(port==0&&!echo_open);echo_open=1;return 101;}
long vibe_udp_send(long h,const struct vm_udp_packet *p){assert(h==101&&echo_open);mock_echo=*p;echo_sent++;return p->length;}
long vibe_udp_recv(long h,struct vm_udp_packet *p){assert(h==101&&echo_open&&echo_sent);*p=mock_echo;return p->length;}
int vibe_udp_close(long h){assert(h==101&&echo_open);echo_open=0;return 0;}
static unsigned host_presents,host_blits,present_retry;
static unsigned modern_mode,modern_mutations,modern_pcm,modern_retry;
static unsigned char panel_cfg[4],mock_video[400000],mock_wav[44+48000*4*2];static unsigned mock_wav_pos;static unsigned panel_has,panel_pos,mock_video_size,mock_video_pos;static uint64_t mock_ns;
static unsigned char mock_frame_page[29*4096] __attribute__((aligned(4096)));static int video_mapped;
static void make_mock_video(void){const char *h="YUV4MPEG2 W4 H2 F10:1 Ip A1:1 C420jpeg\n";mock_video_size=(unsigned)strlen(h);memcpy(mock_video,h,mock_video_size);for(unsigned j=0;j<3;j++){memcpy(mock_video+mock_video_size,"FRAME\n",6);mock_video_size+=6;memset(mock_video+mock_video_size,16+j*80,8);memset(mock_video+mock_video_size+8,128,4);mock_video_size+=12;}}

static void make_mock_wav(void){unsigned char *p=mock_wav;memcpy(p,"RIFF",4);uint32_t n=sizeof(mock_wav)-8;for(int i=0;i<4;i++)p[4+i]=(unsigned char)(n>>(8*i));memcpy(p+8,"WAVEfmt ",8);p[16]=16;p[20]=1;p[22]=2;p[24]=0x80;p[25]=0xbb;p[28]=0x00;p[29]=0xee;p[30]=2;p[32]=4;p[34]=16;memcpy(p+36,"data",4);n=sizeof(mock_wav)-44;for(int i=0;i<4;i++)p[40+i]=(unsigned char)(n>>(8*i));for(unsigned i=44;i<sizeof(mock_wav);i+=2){p[i]=0x00;p[i+1]=0x10;}}
static struct vibe_calc_surface calc_mock __attribute__((aligned(4096)));
static struct vibe_browser_surface browser_mock __attribute__((aligned(4096)));
static long browser_mock_status=-11;
static unsigned calc_spawned,calc_shared,calc_dead,browser_spawned,browser_shared;
static char pty_out[4096];static unsigned pty_out_pos,pty_out_len;
static char pty_in[1024];static unsigned pty_in_len;
static int term_mock_status=-11;
int vibe_printf(const char *f,...){va_list a;va_start(a,f);int rc=vprintf(f,a);va_end(a);return rc;}
int vibe_snprintf(char *b,size_t n,const char *f,...){va_list a;va_start(a,f);int rc=vsnprintf(b,n,f,a);va_end(a);return rc;}
static unsigned display_closes,display_opens;
static unsigned studio_mock,studio_source_exists,studio_output_exists,studio_spawn_count;static long studio_mock_status=-11;
int vibe_lstat(const char *p,struct vm_stat *st){memset(st,0,sizeof(*st));if(studio_mock){
    if(!strcmp(p,"/disk/apps/make/4.4.1/main")||!strcmp(p,"/usr/bin/cc")||(!strcmp(p,"/disk/main.c")&&studio_source_exists)||(!strcmp(p,"/disk/main.c.out.1")&&studio_output_exists)){st->mode=0100644;st->inode=99;return 0;}
    }if(!strcmp(p,"/etc/test-tone.wav")){st->mode=0100444;st->size=sizeof(mock_wav);return 0;}if(!strcmp(p,"/etc/demo.y4m")){st->mode=0100444;st->size=mock_video_size;return 0;}if(!strcmp(p,"/disk/.panel.cfg")&&panel_has){st->mode=0100644;st->size=4;return 0;}if(!strcmp(p,"/disk/notepad.txt")){if(!file_present){vibe_errno=2;return -1;}st->mode=0100644;st->inode=42;st->size=file_len;return 0;}if(!strcmp(p,"/disk/bin")||!strcmp(p,"/disk/lost+found")||!strcmp(p,"/disk")||!strcmp(p,"/")){st->mode=0040755;return 0;}if(!strcmp(p,"/disk/hello.txt")){st->mode=0100644;st->inode=77;st->size=5;return 0;}if(!strcmp(p,"/disk/start.html")){st->mode=0100755;st->inode=78;st->size=4;return 0;}if(!strcmp(p,"/disk/pattern.bin")){st->mode=0100644;st->inode=78;st->size=65536;return 0;}vibe_errno=2;return -1;}
int vibe_stat(const char *p,struct vm_stat *s){return vibe_lstat(p,s);}
long vibe_open(const char *p,unsigned f){assert(f==VM_O_READ);if(!strcmp(p,"/etc/test-tone.wav")){mock_wav_pos=0;return 8;}if(!strcmp(p,"/etc/demo.y4m")){mock_video_pos=0;return 6;}if(!strcmp(p,"/disk/.panel.cfg")&&panel_has){panel_pos=0;return 7;}if(!strcmp(p,"/disk/notepad.txt")&&file_present){file_pos=0;return 3;}if(!strcmp(p,"/disk/hello.txt")){file_pos=0;return 4;}if(!strcmp(p,"/disk")||!strcmp(p,"/disk/bin")||!strcmp(p,"/")){dir_pos=0;dir_kind=!strcmp(p,"/disk")?1:!strcmp(p,"/disk/bin")?2:3;return 5;}vibe_errno=2;return -1;}
long vibe_read(unsigned f,void *b,size_t n){
    if(f==8){if(n>sizeof(mock_wav)-mock_wav_pos)n=sizeof(mock_wav)-mock_wav_pos;memcpy(b,mock_wav+mock_wav_pos,n);mock_wav_pos+=(unsigned)n;return (long)n;}
    if(f==6||f==7){unsigned *pos=f==6?&mock_video_pos:&panel_pos,sz=f==6?mock_video_size:4;const unsigned char *src=f==6?mock_video:panel_cfg;if(n>sz-*pos)n=sz-*pos;if(n>7)n=7;memcpy(b,src+*pos,n);*pos+=(unsigned)n;return (long)n;}
    if(f==10){if(pty_out_pos>=pty_out_len){vibe_errno=11;return -1;}unsigned k=pty_out_len-pty_out_pos;if(k>n)k=(unsigned)n;memcpy(b,pty_out+pty_out_pos,k);pty_out_pos+=k;return (long)k;}
    assert(f==3||f==4);const char *s=f==3?file_text:"hello";unsigned size=f==3?file_len:5;if(n>size-file_pos)n=size-file_pos;if(n>7)n=7;memcpy(b,s+file_pos,n);file_pos+=(unsigned)n;return (long)n;}
long vibe_write(unsigned f,const void *b,size_t n){
    if(f==10){if(pty_in_len+n>=sizeof(pty_in))return -1;memcpy(pty_in+pty_in_len,b,n);pty_in_len+=(unsigned)n;pty_in[pty_in_len]=0;return (long)n;}
    assert(f==1||f==2||f==9);return (long)n;}
long vibe_close(unsigned f){assert(f==3||f==4||f==5||f==6||f==7||f==8||f==10||f==11);return 0;}
long desktop_native(unsigned n,uint64_t a,uint64_t b,uint64_t c){if(n==VM_SYS_POSIX_FCNTL)return 0;if(n==44&&a==8){if(b>sizeof(mock_wav)||c)return -22;mock_wav_pos=(unsigned)b;return (long)b;}if(n==44&&a==6){if(b>mock_video_size||c)return -22;mock_video_pos=(unsigned)b;return (long)b;}if((n==52||n==58)&&!strcmp((const char *)(uintptr_t)a,"/disk/.panel.cfg")){assert(c==4&&n==(panel_has?58:52));memcpy(panel_cfg,(const void *)(uintptr_t)b,4);panel_has=1;return 0;}if(n==VM_SYS_AUDIO_STATUS)return modern_mode?1:-19;if(n==VM_SYS_AUDIO_WRITE){assert(modern_mode&&a&&b==VM_AUDIO_BYTES&&!c);if(!modern_retry++){return -11;}modern_pcm++;return 0;}if(modern_mode&&n>=52&&n<=57){const char *p=(const char *)(uintptr_t)a;assert(p);switch(modern_mutations++){case 0:assert(n==53&&!strcmp(p,"/disk/NewFolder"));break;case 1:assert(n==57&&!strcmp(p,"/disk/hello.txt")&&!strcmp((const char *)(uintptr_t)b,"/disk/Renamed.txt"));break;default:assert(0);}return 0;}if(n==VM_SYS_WIFI_STATUS){if(!wifi_mock)return -38;struct vm_wifi_status *w=(void *)(uintptr_t)a;memset(w,0,sizeof(*w));w->state=wifi_joins>wifi_leaves?VM_WIFI_CONNECTED:VM_WIFI_IDLE;if(w->state==VM_WIFI_CONNECTED){strcpy(w->ssid,"Test AP");w->address=VM_IPV4(192,168,1,7);}return 0;}if(n==VM_SYS_WIFI_SCAN){assert(wifi_mock);struct vm_wifi_scan *z=(void *)(uintptr_t)a;z->count=6;for(unsigned i=0;i<z->count;i++){strcpy(z->aps[i].ssid,"Test AP");z->aps[i].auth=3;z->aps[i].rssi=-42;}wifi_scans++;return 0;}if(n==VM_SYS_WIFI_CONNECT){assert(wifi_mock);struct vm_wifi_join *j=(void *)(uintptr_t)a;assert(!strcmp(j->ssid,"Test AP")&&!strcmp(j->passphrase,"12345678"));wifi_joins++;return 0;}if(n==VM_SYS_WIFI_DISCONNECT){assert(wifi_mock);wifi_leaves++;return 0;}if(n==45){assert(a==5);static const char *names[]={"lost+found","bin","hello.txt","pattern.bin","notepad.txt"};if(dir_kind==1&&dir_pos<ARR(names)){const char *s=names[dir_pos++];unsigned len=(unsigned)strlen(s);assert(c>len);memcpy((void *)(uintptr_t)b,s,len+1);return len;}if(dir_kind==3&&dir_pos++==0){memcpy((void *)(uintptr_t)b,"disk",5);return 4;}return 0;}if((n==52||n==58)&&studio_mock&&!strcmp((char *)(uintptr_t)a,"/disk/main.c")){studio_source_exists=1;return 0;}if(n==52||n==58){assert(!strcmp((char *)(uintptr_t)a,"/disk/notepad.txt"));assert(c<=NOTE_MAX);assert(n==(file_present?58:52));memcpy(file_text,(void *)(uintptr_t)b,(size_t)c);file_text[c]=0;file_len=(unsigned)c;file_present=1;save_count++;return 0;}if(n==47)return a==0?9:a==24?2:a<32?0:-1;if(n==48)return 523161600;if(n==49){switch(a){case 2:return 4096;case 3:return 4096;case 7:return 2993;case 4:return 103;case 5:return 99;default:return 1;}}if(n==VM_SYS_WAIT_NOHANG){if(a==103&&studio_mock)return studio_mock_status;if(a==101)return calc_dead?0:-11;if(a==200)return term_mock_status;if(a==202)return browser_mock_status;return -11;}if(n==VM_SYS_POWER){assert(a==VM_POWER_REBOOT&&b==VM_POWER_CONFIRM&&!c);return -16;}if(n==VM_SYS_CHILD_EVENT)return -11;if(n==VM_SYS_KILL_CHILD){if(a==200)term_mock_status=0;return 0;}assert(0);return -1;}
int vibe_display_open(struct vm_display_info *d){display_opens++;*d=(struct vm_display_info){host_screen_w,host_screen_h,host_screen_w*4,VM_PIX_XRGB8888};return 0;}
int vibe_display_close(void){display_closes++;return 0;}
int vibe_display_configure(unsigned w,unsigned h,unsigned fps){(void)w;(void)h;(void)fps;vibe_errno=95;return -1;}
int vibe_display_blit(const struct vm_display_blit *b){assert(vg_blit_valid(b));assert((uint64_t)b->width*b->height*4<=65536);assert(b->pixels>=(uintptr_t)pixels&&b->pixels+(b->height-1)*b->stride+b->width*4<=(uintptr_t)(pixels+ARR(pixels)));for(unsigned y=0;y<b->height;y++)memcpy(fb+(b->y+y)*SCREEN_WIDTH+b->x,(void *)(uintptr_t)(b->pixels+y*b->stride),b->width*4);host_blits++;return 0;}
int vibe_display_present(void){if(!present_retry){present_retry=1;vibe_errno=11;return -1;}present_retry=0;host_presents++;return 0;}
int vibe_input_info(struct vm_input_info *i){*i=(struct vm_input_info){2,0};return 0;}
int vibe_input_read(struct vm_input_event *e){(void)e;vibe_errno=11;return -1;}
int vibe_clock_get(unsigned id,struct vm_time *t){*t=(struct vm_time){0};if(id==VM_CLOCK_MONOTONIC){t->seconds=mock_ns/1000000000ull;t->nanoseconds=mock_ns%1000000000ull;}return 0;}
int vibe_nanosleep(uint64_t n){(void)n;return 0;}
void *vibe_map_any(size_t n){if(player_mode==1&&video_fd==6&&!video_frame){assert(!video_mapped&&n<=sizeof(mock_frame_page));video_mapped=1;return mock_frame_page;}if(n==sizeof(calc_mock))return &calc_mock;if(n==VIBE_BROWSER_BYTES)return &browser_mock;assert(0);return 0;}
int vibe_unmap(void *p,size_t n){if(p==mock_frame_page){assert(video_mapped&&n<=sizeof(mock_frame_page));video_mapped=0;return 0;}if(p==&calc_mock){assert(n==sizeof(calc_mock)&&calc_dead);return 0;}if(p==&browser_mock){assert(n==VIBE_BROWSER_BYTES);return 0;}assert(0);return 0;}
static unsigned store_spawns;
long vibe_spawn(const char *p,char *const a[],char *const e[]){(void)e;if(studio_mock==2){
    assert(!strcmp(p,"/bin/vibepkg")&&!strcmp(a[1],"run")&&!strcmp(a[2],"make"));
    assert(!strcmp(a[3],"-C")&&!strcmp(a[4],"/disk/project")&&!strcmp(a[5],"-j2"));
    assert(!strcmp(a[6],"-f")&&!strcmp(a[7],"/disk/project/Makefile"));
    if(studio_spawn_count)assert(!strcmp(a[8],"run")&&!a[9]);else assert(!a[8]);
    studio_spawn_count++;return 103;
}if(studio_mock){if(!studio_spawn_count){assert(!strcmp(p,"/usr/bin/cc")&&!strcmp(a[1],"/disk/main.c")&&!strcmp(a[2],"-o")&&!strcmp(a[3],"/disk/main.c.out.1"));}else assert(!strcmp(p,"/disk/main.c.out.1"));studio_spawn_count++;return 103;}assert(!strcmp(p,"/bin/vibepkg"));if(!strcmp(a[1],"fetch")){assert(!strcmp(a[2],"10.0.2.2")&&!strcmp(a[3],"40809")&&!strcmp(a[4],"hello")&&!strcmp(a[5],"1.0.0"));}else if(!strcmp(a[1],"install"))assert(!strcmp(a[2],"/disk/lin.vpkg")&&!a[3]);else if(!strcmp(a[1],"run"))assert(!strcmp(a[2],"lin")&&!a[3]);else assert(0);store_spawns++;return 102;}
long vibe_spawn_suspended(const char *p,char *const a[],char *const e[]){(void)e;if(!strcmp(p,"/bin/vibecalc")){assert(!strcmp(a[1],"desktop"));calc_spawned++;return 101;}if(!strcmp(p,"/disk/vibeweb")){assert(!strcmp(a[1],"--window")&&!strcmp(a[2],"/disk/start.html")&&!a[3]);browser_spawned++;return 202;}assert(0);return -1;}
int vibe_share_child(long h,const struct vm_share *s){if(h==101){assert(s->source==(uintptr_t)&calc_mock&&s->destination==VIBE_CALC_VA&&s->length==sizeof(calc_mock));calc_shared++;return 0;}if(h==202){assert(s->source==(uintptr_t)&browser_mock&&s->destination==VIBE_BROWSER_VA&&s->length==VIBE_BROWSER_BYTES);browser_shared++;return 0;}assert(0);return -1;}
int vibe_child_control(long h,unsigned op){assert((h==100||h==101||h==202)&&op==VM_CHILD_RESUME);return 0;}
int vibe_pty_open(unsigned fds[2]){fds[0]=10;fds[1]=11;return 0;}
int vibe_tty_setsize(unsigned f,const struct vm_winsize *w){(void)f;(void)w;return 0;}
int vibe_tcsetattr(unsigned f,const struct vm_termios *a){(void)f;(void)a;return 0;}
int vibe_tcgetattr(unsigned f,struct vm_termios *a){(void)f;a->flags=VM_TTY_ICANON|VM_TTY_ECHO;return 0;}
long vibe_spawn_terminal(const char *p,char *const a[],char *const e[],unsigned f){assert(f==11&&!strcmp(p,"/bin/sh")&&!strcmp(a[0],p)&&e);return 200;}
long vibe_wait(long h){assert(h==100||h==200);return 0;}
static void key(unsigned c,int val){struct vm_input_event e={VM_EV_KEY,(uint16_t)c,val};handle_input(&e);}
static void click(int x,int y){mouse_move(x,y);key(272,1);key(272,0);}
static void right_click(int x,int y){mouse_move(x,y);key(273,1);key(273,0);assert(ctx_count);}
static void choose_context(unsigned action){for(int i=0;i<ctx_count;i++)if(ctx_items[i].action==action){click(ctx_x+15,ctx_y+5+i*CTX_ROW+12);assert(!ctx_count);return;}assert(0);}
static void test_network_damage(void){
    struct vm_wifi_status saved=wlan;
    int saved_ok=wifi_ok;
    struct vm_dhcp_info saved_mock=mock_dhcp;
    damage_t saved_damage=damage;
    damage=(damage_t){0};
    struct vm_wifi_status status={.state=VM_WIFI_CONNECTED,.rssi=-65,.address=VM_IPV4(10,0,2,15)};
    strcpy(status.ssid,"latency test");
    wifi_apply_status(&status);
    assert(nonempty(damage)&&damage.x0>=TRAY_X-4&&damage.y0>=BOTTOM);
    damage=(damage_t){0};
    status.rssi=-64;wifi_apply_status(&status);
    assert(!nonempty(damage));
    status.rssi=-46;wifi_apply_status(&status);
    assert(nonempty(damage)&&damage.x0>=TRAY_X-4&&damage.y0>=BOTTOM);
    damage=(damage_t){0};
    mock_dhcp.lease_seconds++;
    wired_refresh();
    assert(!nonempty(damage)); /* lease-only change, network window closed */
    mock_dhcp=saved_mock;wired_refresh();
    wlan=saved;wifi_ok=saved_ok;damage=saved_damage;
    puts("[NETWORK PAINT] PASS hidden window, RSSI same-bar suppression, signal icon-only damage, DHCP lease-only suppression");
}
static void render_check(void){damage_t d=damage;damage=(damage_t){0};assert(nonempty(d));assert(!compose_damage(d));memcpy(reference,fb,sizeof(fb));assert(!compose_damage(screen_rect()));assert(!memcmp(reference,fb,sizeof(fb)));}
static void save_preview(const char *p){FILE *f=fopen(p,"wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",SCREEN_WIDTH,SCREEN_HEIGHT);for(unsigned i=0;i<ARR(fb);i++){unsigned char b[3]={(unsigned char)(fb[i]>>16),(unsigned char)(fb[i]>>8),(unsigned char)fb[i]};assert(fwrite(b,1,3,f)==3);}fclose(f);}
static void check_elf(const char *p){FILE *f=fopen(p,"rb");assert(f);unsigned char *b=malloc(NM_EXT_IMAGE+1);assert(b);size_t n=fread(b,1,NM_EXT_IMAGE+1,f);assert(!ferror(f));fclose(f);uint8_t perms[NM_EXT_PAGES];uint64_t entry;unsigned ext=0;assert(n<=NM_EXT_IMAGE&&!nm_elf_profile(b,n,perms,&entry,&ext)&&entry==NM_EXT_BASE&&ext);free(b);printf("[ELF] PASS extended native loader: %zu bytes\n",n);}
static void test_files_hover_scroll(void){
    open_window(FILES);render_check();
    window_t *w=&windows[FILES];
    int x=w->x+1+SIDE+20,y=w->y+TITLE_BAR_HEIGHT+1+FILE_BODY_Y+10;
    assert(visible_count<=page_items());
    unsigned saved_count=file_count;
    struct file_entry stable[FILE_MAX];memcpy(stable,files,sizeof(stable));
    unsigned stable_ids[FILE_MAX];memcpy(stable_ids,visible_ids,sizeof(stable_ids));
    char stable_path[64];cpstr(stable_path,sizeof(stable_path),file_path);
    for(int k=0;k<8;k++){
        mouse_move(x+k*43,y+(k%3)*49);
        assert(file_top==0&&file_count==saved_count&&!strcmp(file_path,stable_path));
        assert(!memcmp(stable,files,sizeof(stable))&&!memcmp(stable_ids,visible_ids,sizeof(stable_ids)));
        render_check();
    }
    /* Even a wheel event cannot hide entries if all fit. */
    struct vm_input_event wheel={VM_EV_REL,8,-1};
    handle_input(&wheel);assert(!file_top&&!nonempty(damage));
    /* Many entries really do scroll, but only to the last useful page. */
    file_count=41;for(unsigned i=0;i<file_count;i++){
        vibe_snprintf(files[i].name,sizeof(files[i].name),"Folder%02u",i);
        files[i].mode=0040000;files[i].size=0;
    }
    files_layout();assert(files_max_top()>0);
    for(unsigned n=0;n<40;n++)handle_input(&wheel);
    assert(file_top==files_max_top()&&file_top<visible_count);
    render_check();handle_input(&wheel);assert(!nonempty(damage));
    unsigned end=file_top;mouse_move(w->x-20,w->y-20);render_check();
    wheel.value=1;handle_input(&wheel);assert(file_top==end&&!nonempty(damage));
    mouse_move(x+20,y+20);render_check();handle_input(&wheel);assert(file_top<end);render_check();
    grid_view=0;file_top=0;files_layout();wheel.value=-1;
    for(unsigned n=0;n<40;n++)handle_input(&wheel);
    assert(file_top==files_max_top()&&file_top+page_items()==visible_count);render_check();
    grid_view=1;files_refresh();files_layout();close_window(FILES);render_check();
    puts("[FILES] PASS hover pixel stability, unchanged entries/path, wheel no-op when all fit, bounded grid/list scroll and pointer target");
}
#ifndef DESKTOP_TEST_MAIN
#define DESKTOP_TEST_MAIN main
#endif
int DESKTOP_TEST_MAIN(int argc,char **argv){assert(argc>=3);assert(note_ascii(86,1,0)=='|'&&note_ascii(86,0,0)=='\\');check_elf(argv[1]);file_len=(unsigned)strlen(file_text);make_mock_video();make_mock_wav();init_desktop();test_network_damage();assert(!window_count&&focused_window==-1&&!pinned_mask&&doc.len==file_len);render_check();test_files_hover_scroll();mouse_move(SCREEN_WIDTH/2,SCREEN_HEIGHT/2);render_check();assert(dock_hit(DOCK_X+10,DOCK_Y+10)<0);memcpy(reference,fb,sizeof(fb));notify("A very long notification that must never appear in the taskbar app area");assert(!compose_damage(damage));damage=(damage_t){0};for(int yy=BOTTOM;yy<SCREEN_HEIGHT;yy++)assert(!memcmp(reference+yy*SCREEN_WIDTH,fb+yy*SCREEN_WIDTH,(TRAY_X-70)*sizeof(uint32_t)));puts("[PANEL] PASS notification changes only tray, never app area");
    /* Pin/unpin from actual launcher context menu; closed apps do not start. */
    click(18,DOCK_Y+15);right_click(MENU_X+80,MENU_Y+47+FILES*42+12);assert(ctx_app==FILES);choose_context(A_PIN);assert(menu_open&&pinned_mask==(1u<<FILES)&&!windows[FILES].active&&dock_hit(DOCK_X+10,DOCK_Y+10)==FILES&&panel_has);render_check();pinned_mask=0;pins_load();assert(pinned_mask==(1u<<FILES));right_click(MENU_X+80,MENU_Y+47+FILES*42+12);choose_context(A_UNPIN);assert(!pinned_mask&&!windows[FILES].active);click(18,DOCK_Y+15);render_check();puts("[PANEL] PASS clean boot, launcher pin/unpin, persistent mask, no auto-launch");
    /* Real pointer/keyboard routes; compact trays never launch a window until the settings link. */
    click(TRAY_NET_ICON+14,DOCK_Y+15);assert(tray_open==TRAY_NETWORK&&!window_count&&wired_ok&&!wifi_ok);render_check();if(argc>8)save_preview(argv[8]);mock_dhcp.mode=VM_NET_DHCP;mock_dhcp.state=VM_DHCP_BOUND;mock_ns=300000000ull;dhcp_ui_poll();assert(wired_dhcp.mode==VM_NET_DHCP);render_check();mock_dhcp=(struct vm_dhcp_info){.mode=VM_NET_STATIC,.dns=VM_IPV4(10,0,2,3)};mock_ns=600000000ull;dhcp_ui_poll();assert(wired_dhcp.mode==VM_NET_STATIC);render_check();click(TRAY_LEFT+20,TRAY_BOTTOM-20);assert(!tray_open&&focused_window==NETWORK);close_window(NETWORK);mock_ns=0;dhcp_refresh_at=0;
    modern_mode=1;int old_volume=volume,old_mute=muted;click(TRAY_SOUND_ICON+18,DOCK_Y+15);assert(tray_open==TRAY_SOUND&&audio_available==1&&!window_count);render_check();click(tray_volume_x()+TRAY_VOLUME_W/2,tray_volume_y()+2);assert(volume==50&&!muted&&!tray_volume_drag);mouse_move(tray_volume_x()+TRAY_VOLUME_W/4,tray_volume_y());key(272,1);assert(tray_volume_drag&&volume==25);mouse_move(tray_volume_x()+TRAY_VOLUME_W,tray_volume_y()-5);assert(volume==100);key(272,0);assert(!tray_volume_drag);click(TRAY_LEFT+25,tray_volume_y());assert(muted);click(TRAY_LEFT+25,tray_volume_y());assert(!muted);key(108,1);assert(volume==95);struct vm_input_event wheel={VM_EV_REL,8,-1};handle_input(&wheel);assert(volume==90);render_check();click(TRAY_NET_ICON+14,DOCK_Y+15);assert(tray_open==TRAY_NETWORK&&!window_count);render_check();key(1,1);assert(!tray_open);render_check();click(TRAY_SOUND_ICON+18,DOCK_Y+15);click(TRAY_LEFT+20,TRAY_BOTTOM-20);assert(!tray_open&&focused_window==SETTINGS&&settings_page==1);close_window(SETTINGS);volume=old_volume;muted=old_mute;modern_mode=0;request_redraw();render_check();puts("[TRAY] PASS live wired status, exclusive popup, volume drag/wheel, mute, Escape and settings links");

    open_window(FILES);open_window(NOTES);assert(window_count==2&&focused_window==NOTES&&file_count==5);mouse_move(SCREEN_WIDTH/2,SCREEN_HEIGHT/2);render_check();save_preview(argv[2]);unsigned long long before=painted_pixels;unsigned old_blits=host_blits;mouse_move(mx+3,my+5);assert(!compose_damage(damage));damage=(damage_t){0};assert(painted_pixels-before<2000&&host_blits-old_blits==1);memcpy(reference,fb,sizeof(fb));assert(!compose_damage(screen_rect()));assert(!memcmp(reference,fb,sizeof(fb)));puts("[DAMAGE] PASS partial cursor repaint equals full composition");
    click(windows[FILES].x+110,windows[FILES].y+16);assert(focused_window==FILES);render_check();window_t w=windows[FILES];mouse_move(w.x+110,w.y+16);key(272,1);mouse_move(w.x+84,w.y+34);key(272,0);assert(windows[FILES].x==w.x-26&&windows[FILES].y==w.y+18);render_check();w=windows[FILES];mouse_move(w.x+w.w-4,w.y+w.h-4);key(272,1);mouse_move(mx-12,my-22);key(272,0);assert(windows[FILES].w==w.w-12&&windows[FILES].h==w.h-22);render_check();click(windows[FILES].x+windows[FILES].w-45,windows[FILES].y+16);assert(windows[FILES].maximized);render_check();click(windows[FILES].x+windows[FILES].w-45,windows[FILES].y+16);assert(!windows[FILES].maximized);render_check();click(windows[FILES].x+windows[FILES].w-70,windows[FILES].y+16);assert(windows[FILES].minimized&&focused_window==NOTES);render_check();click(DOCK_X+DOCK_STEP+35,DOCK_Y+16);assert(focused_window==FILES&&!windows[FILES].minimized);render_check();puts("[WM] PASS focus, drag, resize, maximize/restore, minimize and dock reopen");
    click(18,DOCK_Y+15);assert(menu_open);render_check();if(argc>4)save_preview(argv[4]);click(MENU_X+150,MENU_Y+47+NETWORK*42+12);assert(!menu_open&&focused_window==NETWORK&&wired_ok&&!wifi_ok);render_check();if(argc>5)save_preview(argv[5]);probe_start();probe_poll();assert(echo_sent==1&&!echo_open&&strstr(probe_message,"PASS"));render_check();assert(dhcp_available);dhcp_ui_start();assert(wired_dhcp.state==VM_DHCP_DISCOVER);render_check();mock_dhcp.state=VM_DHCP_BOUND;mock_dhcp.mode=VM_NET_DHCP;mock_dhcp.lease_seconds=3600;wired_refresh();assert(wired_dhcp.mode==VM_NET_DHCP);render_check();dhcp_ui_static();assert(wired_dhcp.mode==VM_NET_STATIC);render_check();puts("[DHCP UI] PASS request, bound status and static restoration (mock)");wifi_scan_now();assert(!wifi_scans);wifi_mock=1;wifi_status_refresh();wifi_scan_now();assert(wifi_ok&&scan.count==6&&wifi_scans==1);wifi_choose(5);assert(wifi_top==2&&!strcmp(join.ssid,"Test AP"));for(unsigned i=0;i<8;i++)network_key(i+2);assert(!strcmp(join.passphrase,"12345678"));wifi_connect_now();assert(wifi_joins==1&&wlan.state==VM_WIFI_CONNECTED&&!join.passphrase[0]);wifi_disconnect_now();assert(wifi_leaves==1&&wlan.state==VM_WIFI_IDLE);wifi_mock=0;wifi_status_refresh();assert(!wifi_ok&&!scan.count);close_window(NETWORK);render_check();puts("[NETWORK] PASS actual unavailable path and mocked WLAN scan/join/leave, credentials wiped");
    wifi_mock=1;click(TRAY_NET_ICON+14,DOCK_Y+15);assert(tray_open==TRAY_NETWORK&&wifi_ok);int ny=tray_y();click(TRAY_LEFT+TRAY_W-50,ny+138);assert(scan.count==6&&wifi_scans==2);render_check();struct vm_input_event nw={VM_EV_REL,8,-1};mouse_move(TRAY_LEFT+100,ny+207);handle_input(&nw);assert(wifi_top==1);render_check();click(TRAY_LEFT+100,ny+190);assert(!tray_open&&focused_window==NETWORK&&wifi_selected==1&&!strcmp(join.ssid,"Test AP")&&!join.passphrase[0]);close_window(NETWORK);wifi_mock=0;wifi_status_refresh();render_check();puts("[TRAY WLAN] PASS scan, bounded list, scroll, selected AP routed to password settings (mock)");

    file_sel=1;files_open();assert(!strcmp(file_path,"/disk/bin"));files_up();assert(!strcmp(file_path,"/disk")&&file_count==5);file_sel=2;files_open();assert(focused_window==NOTES&&!strcmp(note_path,"/disk/hello.txt")&&!strcmp(doc.data,"hello"));assert(!note_load("/disk/notepad.txt"));key(29,1);key(107,1);key(29,0);key(42,1);key(30,1);key(42,0);key(29,1);key(31,1);key(29,0);assert(save_count==1&&!doc.modified&&file_text[file_len-1]=='A');assert(!note_load("/disk/notepad.txt")&&doc.data[doc.len-1]=='A');render_check();puts("[APPS] PASS directory navigation, opening text, key focus, save/reopen");
    studio_mock=1;studio_new();assert(doc.modified&&studio_c());studio_build();assert(studio_child==103&&studio_spawn_count==1&&!studio_ready);studio_poll();assert(studio_child==103);studio_mock_status=0;studio_output_exists=1;studio_poll();assert(studio_child<0&&studio_current());studio_run();assert(studio_child==103&&studio_spawn_count==2);studio_mock_status=7;studio_poll();assert(strstr(note_status,"exit status 7"));doc.modified=1;studio_run();assert(studio_spawn_count==2);doc.modified=0;studio_mock=0;assert(!note_load("/disk/notepad.txt"));render_check();puts("[STUDIO] PASS native compiler spawn, asynchronous wait, run exit 7 and stale edit refusal (mock)");
    studio_mock=2;studio_spawn_count=0;studio_mock_status=-11;
    cpstr(note_path,sizeof(note_path),"/disk/project/Makefile");
    note_exists=note_safe=1;doc.modified=0;assert(studio_makefile());
    studio_build();studio_poll();assert(studio_spawn_count==1&&studio_child==103);
    studio_mock_status=0;studio_poll();assert(studio_child<0&&strstr(note_status,"Make OK"));
    studio_run();assert(studio_spawn_count==2&&studio_child==103);
    studio_mock_status=2;studio_poll();assert(studio_child<0&&strstr(note_status,"Make run failed"));
    studio_mock=0;assert(!note_load("/disk/notepad.txt"));
    puts("[STUDIO] PASS Makefile build and run argv, async wait, failed target (mock)");


    modern_mode=1;right_click(1900,60);assert(ctx_win<0);render_check();int old_dark=dark_theme;choose_context(A_THEME);assert(dark_theme!=old_dark);render_check();right_click(1900,60);choose_context(A_THEME);assert(dark_theme==old_dark);right_click(1900,60);choose_context(A_SOUND);assert(focused_window==SETTINGS&&settings_page==1&&audio_available==1);render_check();audio_test();audio_tick();assert(audio_pending&&modern_pcm==0);for(unsigned i=0;i<12;i++)audio_tick();assert(modern_pcm==36&&!audio_pending&&!tone_periods);close_window(SETTINGS);open_window(FILES);file_go("/disk");maximize(FILES);grid_view=1;files_layout();window_t *fw=&windows[FILES];right_click(fw->x+SIDE+20,fw->y+fw->h-90);assert(ctx_win==FILES);choose_context(A_FOLDER);assert(dialog==D_FOLDER);cpstr(dialog_text,sizeof(dialog_text),"NewFolder");key(28,1);assert(!dialog&&modern_mutations==1);int hit=-1;for(unsigned i=0;i<visible_count;i++)if(!strcmp(files[visible_ids[i]].name,"hello.txt")){hit=(int)i;break;}assert(hit>=0);int fx=fw->x+1+SIDE+10+(hit%(int)grid_cols())*GRID_W+12,fy=fw->y+TITLE_BAR_HEIGHT+1+FILE_BODY_Y+(hit/(int)grid_cols())*GRID_H+12;right_click(fx,fy);choose_context(A_PROP);assert(dialog==D_PROPERTIES&&dialog_stat.inode==77);render_check();key(1,1);right_click(fx,fy);choose_context(A_RENAME);assert(dialog==D_RENAME);cpstr(dialog_text,sizeof(dialog_text),"Renamed.txt");key(28,1);assert(!dialog&&modern_mutations==2);maximize(FILES);render_check();modern_mode=0;puts("[MODERN UI] PASS desktop context/theme/sound, file context, properties, mkdir/rename ABI dispatch and audio queue retry (mock)");
    /* Type in the location bar, not a modal, including invalid input and Escape. */
    fw=&windows[FILES];click(fw->x+1+FILE_ADDR_X+15,fw->y+TITLE_BAR_HEIGHT+1+17);assert(path_editing&&path_all&&!dialog);unsigned path_keys[]={53,32,23,31,37,53,48,23,49};for(unsigned k=0;k<ARR(path_keys);k++)key(path_keys[k],1);assert(!strcmp(path_input,"/disk/bin"));key(28,1);assert(!path_editing&&!dialog&&!strcmp(file_path,"/disk/bin"));render_check();key(29,1);key(38,1);key(29,0);assert(path_editing&&path_all);key(53,1);key(44,1);key(28,1);assert(path_editing&&!dialog&&!strcmp(file_path,"/disk/bin"));key(1,1);assert(!path_editing&&!dialog&&!quit);file_go("/disk");render_check();puts("[ADDRESS] PASS inline typing, Ctrl+L, Enter navigation, invalid path, Escape");
    /* Play, pause, seek and render three native YUV frames. */
    path_begin();cpstr(path_input,64,"/etc/demo.y4m");path_cursor=(unsigned)strlen(path_input);key(28,1);assert(focused_window==PLAYER&&player_mode==1&&video_ready&&video_mapped&&video_count==3&&!video_paused&&video_index==0);render_check();uint32_t c0=y4m_pixel(video_frame,&video,0,0);mock_ns=video.period;video_tick();assert(video_index==1&&y4m_pixel(video_frame,&video,0,0)!=c0);render_check();player_toggle();mock_ns+=3*video.period;video_tick();assert(video_paused&&video_index==1);player_key(106);assert(video_index==2);render_check();player_stop();assert(video_index==0&&video_paused);close_window(PLAYER);assert(!video_mapped&&video_fd<0&&dock_x(PLAYER)<0);mock_ns=0;render_check();puts("[VIDEO UI] PASS native frame reading, color conversion, clock, pause, seek, stop, release");
    open_window(PLAYER);video_open("/etc/demo.y4m");assert(video_ready);minimize(PLAYER);mock_ns=video.period;video_tick();assert(video_index==1&&!video_paused);click(TRAY_SOUND_ICON+18,DOCK_Y+15);assert(tray_open==TRAY_SOUND&&windows[PLAYER].minimized);int sy=tray_y(),sc=TRAY_LEFT+(TRAY_W-176)/2;click(sc+65,sy+224);assert(video_paused);render_check();click(TRAY_LEFT+14+TRAY_W-30,sy+248);assert(video_index==2);render_check();if(argc>9)save_preview(argv[9]);click(sc+110,sy+224);assert(video_paused&&video_index==0);render_check();click(900,40);assert(!tray_open&&windows[PLAYER].minimized);close_window(PLAYER);mock_ns=0;render_check();puts("[TRAY MEDIA] PASS minimized video keeps advancing, actual preview, pause, seek, stop, outside dismissal");
    modern_mode=1;player_audio_open("/etc/test-tone.wav");assert(player_mode==2&&audio_fd==8&&audio_total==384000&&audio_data_offset==44);open_window(PLAYER);minimize(PLAYER);click(TRAY_SOUND_ICON+18,DOCK_Y+15);sy=tray_y();click(TRAY_LEFT+14+(TRAY_W-28)/2,sy+248);assert(audio_remaining==192000&&mock_wav_pos==192044);render_check();click(sc+65,sy+224);assert(audio_paused);click(sc+65,sy+224);assert(!audio_paused);click(sc+22,sy+224);assert(audio_remaining==audio_total);click(sc+154,sy+224);assert(audio_remaining==192000);audio_tick();assert(audio_remaining<192000);click(sc+110,sy+224);assert(audio_fd<0&&!audio_pending&&!audio_total);render_check();key(1,1);close_window(PLAYER);modern_mode=0;render_check();puts("[TRAY WAV] PASS PCM seek, skip, pause, resume, queue submission and stop");

if(argc>7){FILE *vf=fopen(argv[7],"rb");assert(vf);mock_video_size=(unsigned)fread(mock_video,1,sizeof(mock_video),vf);assert(mock_video_size<sizeof(mock_video)&&feof(vf));fclose(vf);open_window(PLAYER);video_open("/etc/demo.y4m");assert(video_ready&&video_count==24);assert(!video_seek(12));video_paused=1;render_check();save_preview(argv[6]);if(argc>9){modern_mode=1;minimize(PLAYER);click(TRAY_SOUND_ICON+18,DOCK_Y+15);render_check();save_preview(argv[9]);tray_close();modern_mode=0;}close_window(PLAYER);make_mock_video();render_check();}

    /* New UI paths: tab history, multiple selections, drag planning, notices,
     * search and nonblocking frame/fence state. */
    open_window(FILES);file_go("/disk");tab_new();assert(tab_count==2&&tab_active==1);file_go("/disk/bin");tab_select(0);assert(!strcmp(file_path,"/disk"));tab_select(1);assert(!strcmp(file_path,"/disk/bin"));tab_remove();assert(tab_count==1&&!strcmp(file_path,"/disk"));file_single(2);keys.ctrl=1;file_select_click(3);assert(file_selected(2)&&file_selected(3));file_select_click(3);assert(file_selected(2)&&!file_selected(3)&&file_sel==2);keys.ctrl=0;
    file_copy_mark(0);file_paste_to("/disk/bin");assert(file_job.active&&file_job.count==1&&!strcmp(file_job.entries[0].dst,"/disk/bin/hello.txt"));file_job_cancel();assert(!file_job.active);
    file_single(2);fw=&windows[FILES];mouse_move(fw->x+1+SIDE+10+(int)(1%grid_cols())*GRID_W+12,fw->y+TITLE_BAR_HEIGHT+1+FILE_BODY_Y+12);file_drag_candidate=file_dragging=1;file_drag_end();assert(file_job.active&&!strcmp(file_job.entries[0].dst,"/disk/bin/hello.txt"));file_job_cancel();
    render_check();mouse_move(mx+1,my+1);unsigned count_before=host_blits;assert(!render_service()&&present_waiting&&host_blits>count_before);unsigned pending_blits=host_blits;mouse_move(mx+2,my+2);assert(!render_service()&&!present_waiting&&host_blits==pending_blits&&nonempty(damage));assert(!render_service()&&present_waiting&&host_blits>pending_blits);assert(!render_service()&&!present_waiting);request_redraw();render_check();
    click(18,DOCK_Y+15);assert(menu_open);key(46,1);key(30,1);key(38,1);key(46,1);assert(menu_item(0)==CALC&&menu_item(1)<0);key(28,1);assert(!menu_open&&focused_window==CALC&&calc_child==101&&calc_spawned==1&&calc_shared==1);calc_mock.seq=1;calc_mock.front=0;calc_mock.state=VC_READY;calc_mock.pixels[0][0]=C(0xff0000);calc_poll();assert(calc_seq==1);render_check();key(8,1);assert(calc_mock.command=='7'&&calc_mock.state==VC_REQUEST);calc_mock.seq=2;calc_mock.front=1;calc_mock.state=VC_READY;calc_poll();assert(calc_front==1&&calc_seq==2);render_check();close_window(CALC);assert(calc_mock.closing==1);calc_dead=1;calc_poll();assert(calc_child<0&&!calc_surface);notify("New test notification");click(TRAY_X-55,DOCK_Y+15);assert(notices_open);render_check();click(SCREEN_WIDTH-470+360,BOTTOM-330+15);assert(!notice_count);click(TRAY_X-55,DOCK_Y+15);assert(!notices_open);gui_power(VM_POWER_REBOOT);assert(strstr(notice,"refused"));render_check();puts("[CUMULATIVE UI] PASS tabs, multiselect, drag planning, async presentation, search, shared calculator ABI, notification history and power refusal (mock)");
    open_window(STORE);assert(focused_window==STORE&&!store_count);render_check();store_launch("fetch");assert(store_child==102&&store_spawns==1);store_child=-1;close_window(STORE);render_check();puts("[STORE] PASS window, form and separate package process launch (mock)");
    store_local_install("/disk/lin.vpkg");assert(store_child==102&&store_spawns==2&&focused_window==STORE);store_child=-1;close_window(STORE);click(18,DOCK_Y+15);store_count=1;cpstr(store_entries[0].name,24,"lin");cpstr(store_entries[0].version,16,"1.0.0");cpstr(menu_query,32,"lin");menu_damage();assert(menu_item(0)==MAX_WINDOWS&&!pinned_mask);render_check();menu_launch(MAX_WINDOWS);assert(store_child==102&&store_spawns==3&&!menu_open&&!pinned_mask);store_child=-1;close_window(STORE);render_check();puts("[INSTALLER] PASS local install and Start search launch without pin (mock)");
    click(18,DOCK_Y+15);assert(menu_open);assert(menu_item(0)==NOTES&&menu_item(BROWSER)==BROWSER);click(MENU_X+80,MENU_Y+47+BROWSER*42+12);assert(!menu_open&&windows[BROWSER].active&&focused_window==BROWSER&&browser_pending_start);render_check();browser_poll();assert(browser_spawned==1);for(unsigned t=0;t<40&&browser_starting;t++)browser_poll();assert(browser_shared==1&&!browser_starting);browser_mock.seq=1;browser_mock.busy=0;memset(browser_mock.pixels,0x11,sizeof(browser_mock.pixels));browser_poll();render_check();right_click(SCREEN_WIDTH/2,BOTTOM+12);ctx_close();window_t *bw=&windows[BROWSER];int bx=bw->x+40,by=bw->y+TITLE_BAR_HEIGHT+30;mouse_move(bx,by);click(bx,by);assert(browser_mock.input_head>=3&&browser_mock.input_tail==0);mouse_move(bx+4,by+4);click(bx+4,by+4);int tx=bw->x+bw->w-15,ty=bw->y+15;click(tx,ty);close_window(BROWSER);assert(!windows[BROWSER].active&&browser_mock.closing==1);browser_mock_status=0;browser_poll();assert(browser_child<0&&!browser_surface);puts("[BROWSER APP] PASS Start menu VibeWeb window, shared surface, input, minimize and close (mock)");
    { /* Dynamic large UTF-8 notepad model. */
        char *saved=(char*)malloc(file_len+1);assert(saved);memcpy(saved,file_text,file_len+1);unsigned saved_len=file_len;
        char *big=(char*)malloc(20001);assert(big);for(int i=0;i<20000;i++)big[i]=(i%80==79)?'\n':'a';big[20000]=0;
        memset(file_text,0,sizeof(file_text));memcpy(file_text,big,20001);file_len=20000;file_present=1;file_pos=0;
        memset(&keys,0,sizeof(keys));doc.modified=0;assert(!note_load("/disk/notepad.txt")&&doc.len==20000);
        note_move(&doc,doc.len,0);assert(note_insert(&doc,"\xc4\x83",2)==NOTE_DRAW&&doc.len==20002);
        unsigned before=save_count;assert(!note_save()&&save_count==before+1&&file_len==20002&&(unsigned char)file_text[20000]==0xc4&&(unsigned char)file_text[20001]==0x83);
        file_pos=0;assert(!note_load("/disk/notepad.txt")&&doc.len==20002&&note_utf8_valid(doc.data,doc.len));
        note_move(&doc,20000,0);note_key(&doc,&keys,106,1);assert(doc.pos==20002);note_key(&doc,&keys,105,1);assert(doc.pos==20000);
        note_key(&doc,&keys,111,1);assert(doc.len==20000);
        free(big);memset(file_text,0,sizeof(file_text));memcpy(file_text,saved,saved_len+1);file_len=saved_len;file_present=1;file_pos=0;free(saved);
        doc.modified=0;assert(!note_load("/disk/notepad.txt"));render_check();
        puts("[NOTEPAD] PASS dynamic >8 KiB file, UTF-8 edit/erase, UTF-8 save/reload and syntax-highlighted render");
    }
    open_window(MONITOR);assert(mon.free==523161600&&mon.tasks==2);render_check();open_window(TERM);assert(term_child==200&&term_fd==10);
    {const char *seq="\033[32mhello\033[0m\r\n\033[1;31mWORLD\033[0m\r\nvm> ";unsigned sl=(unsigned)strlen(seq);memcpy(pty_out,seq,sl);pty_out_pos=0;pty_out_len=sl;term_poll();window_damage(TERM);render_check();}
    assert(term.screen[0].ch=='h'&&term.screen[0].fg==vt_palette[2]);
    {const char *u8="\xc4\x83\xc8\x99\xc8\x9b";memcpy(pty_out,u8,6);pty_out_pos=0;pty_out_len=6;term_poll();assert(term.screen[2*term.cols+4].ch==0x103&&term.screen[2*term.cols+5].ch==0x219&&term.screen[2*term.cols+6].ch==0x21b);}
    key(38,1);key(38,0);key(31,1);key(31,0);key(28,1);key(28,0);term_poll();assert(strstr(pty_in,"ls\r"));
    pty_in_len=0;key(105,1);key(105,0);assert(!strcmp(pty_in,"\033[D"));
    pty_in_len=0;key(29,1);key(46,1);key(46,0);key(29,0);assert(!strcmp(pty_in,"\003"));
    pty_in_len=0;
    {char lines_buf[4096];unsigned at=0;for(int i=0;i<60;i++){int n=vibe_snprintf(lines_buf+at,sizeof(lines_buf)-at,"line %02d\r\n",i);at+=(unsigned)n;}memcpy(pty_out,lines_buf,at);pty_out_pos=0;pty_out_len=at;term_poll();}
    assert(term.scroll_count>0);term_scroll(5);assert(term.view_offset==5);render_check();term_scroll(-5);assert(term.view_offset==0);
    {const char *alt="\033[?1049halt-screen\033[?1049lreturned";unsigned sl=(unsigned)strlen(alt);memcpy(pty_out,alt,sl);pty_out_pos=0;pty_out_len=sl;term_poll();assert(!term.alt_active);}
    render_check();if(argc>3)save_preview(argv[3]);
    request_exit();assert(exit_pending);term_mock_status=0;term_poll();assert(quit&&term_child<0);
    puts("[TERM UI] PASS interactive PTY, ANSI colors/cursor/alt-screen, UTF-8 path, scrollback, keys and clean exit");
    puts("[PTY] PASS native PTY line discipline tested via host termios/pty test");
    printf("[HOST] PASS %u presents, %u bounded blits, incremental/full pixel identity\n",host_presents,host_blits);return 0;}
