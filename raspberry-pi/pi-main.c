/* Experimental real-hardware diagnostics: V3D, DWC2 and CYW43 SDIO.
 * Single core, cooperative desktop with FAT32; not the full VibeMach OS. */
#include "pi.h"
#include "platform.h"
#include "hal/hal.h"
#include "printf.h"
#include "string.h"
#include "fat32.h"
#include "dhcp.h"
#include "cyw43.h"
#include "sdio_arasan.h"
#include "v3d.h"
#include "usb/usb_hid.h"
static uint32_t triangle[128*128] __attribute__((aligned(64)));
static wifi_scan_result_t aps[16];static unsigned ap_count;
static int usb_ok,wifi_ok,gpu_ok,mouse_log;
int pi_gpu_ready(void){return gpu_ok&&v3d_available();}
static uint8_t old_keys[8],pending[8];static unsigned pending_i,pending_n;
static unsigned key_char(uint8_t code,int shift){if(code>=4&&code<=29)return (shift?'A':'a')+code-4;if(code>=30&&code<=39){static const char norm[]="1234567890",up[]="!@#$%^&*()";return (unsigned)(shift?up[code-30]:norm[code-30]);}switch(code){case 40:return '\n';case 41:return 27;case 42:return '\b';case 43:return '\t';case 44:return ' ';case 45:return shift?'_':'-';case 46:return shift?'+':'=';case 47:return shift?'{':'[';case 48:return shift?'}':']';case 49:return shift?'|':'\\';case 51:return shift?':':';';case 52:return shift?'"':'\'';case 53:return shift?'~':'`';case 54:return shift?'<':',';case 55:return shift?'>':'.';case 56:return shift?'?':'/';default:return 0;}}
static int input_char(void){pi_usb_poll();int c=pi_getc();if(c>=0)return c;if(!usb_ok)return -1;if(pending_i<pending_n)return pending[pending_i++];uint8_t b[8]={0};int n=hal_usb_keyboard_poll(b,sizeof(b));if(n==8){pending_i=pending_n=0;for(unsigned i=2;i<8;i++){uint8_t k=b[i];if(k<4)continue;int seen=0;for(unsigned j=2;j<8;j++)if(old_keys[j]==k)seen=1;if(!seen){unsigned ch=key_char(k,(b[0]&0x22)!=0);if(ch)pending[pending_n++]=(uint8_t)ch;}}memcpy(old_keys,b,8);if(pending_n)return pending[pending_i++];}if(mouse_log){uint8_t r[8];int m=hal_usb_mouse_poll(r,sizeof(r));if(m>=3&&(r[0]||r[1]||r[2]))printf("[MOUSE] buttons %u dx %d dy %d\n",r[0],(int8_t)r[1],(int8_t)r[2]);}return -1;}
static int line_read(char *s,unsigned cap,int secret){unsigned n=0;s[0]=0;for(;;){int c=input_char();if(c<0){sleep_ms(2);continue;}if(c==27){s[0]=0;printf("\nCancelled\n");return -1;}if(c=='\r'||c=='\n'){s[n]=0;printf("\n");return (int)n;}if(c==8||c==127){if(n){s[--n]=0;printf("\b \b");}continue;}if(c>=32&&c<=126&&n+1<cap){s[n++]=(char)c;s[n]=0;pi_putc(secret?'*':(char)c);pi_screen_flush();}}}
static void safe_ssid(char s[33]){s[32]=0;for(unsigned j=0;s[j];j++)if((unsigned char)s[j]<32||(unsigned char)s[j]>126)s[j]='?';}
static void print_ssid(const char *s){for(unsigned j=0;j<32&&s[j];j++){unsigned char c=(unsigned char)s[j];pi_putc(c>=32&&c<=126?(char)c:'?');}}
static void status(void){printf("[STATUS] V3D %s | USB host %s | WLAN %s\n",gpu_ok?"self-test PASS":"unavailable/failed",usb_ok?"ready":"failed",cyw43_available()?"ready":"not initialized");if(cyw43_available()){wifi_status_t s;if(!cyw43_status(&s)){safe_ssid(s.ssid);uint32_t ip=s.state==WIFI_STATE_CONNECTED?s.ip:0;printf("[WIFI] state %d SSID %s RSSI %d IPv4 %u.%u.%u.%u\n",s.state,s.ssid,s.rssi,ip>>24,(ip>>16)&255,(ip>>8)&255,ip&255);}}}
static void scan_wifi(void){if(!cyw43_available()){printf("[WIFI] Firmware/driver not ready\n");return;}int n=cyw43_scan(aps,16);if(n<0){ap_count=0;printf("[WIFI] Scan failed\n");return;}ap_count=(unsigned)n;for(unsigned i=0;i<ap_count;i++){printf("%u  ",i+1);print_ssid(aps[i].ssid);printf("  ch %u  %d dBm  auth %u\n",aps[i].channel,(int)aps[i].rssi,aps[i].auth);}}
static void join_wifi(void){if(!cyw43_available()){printf("[WIFI] unavailable\n");return;}char ssid[33]={0},pass[65]={0};printf("SSID (exact, US ASCII): ");int n=line_read(ssid,sizeof(ssid),0);if(n<=0)return;printf("WPA2 passphrase (empty for open): ");n=line_read(pass,sizeof(pass),1);if(n>=0&&(n==0||n>=8)){dhcp_clear();int r=pi_wifi_join(ssid,pass[0]?pass:0);printf("[WIFI] join+DHCP returned %d\n",r);status();}else if(n>=0)printf("[WIFI] Invalid WPA2 passphrase length\n");volatile char *p=pass;for(unsigned i=0;i<sizeof(pass);i++)p[i]=0;}
static void usb_list(void){if(!usb_ok){printf("[USB] host not ready\n");return;}int n=hal_usb_get_device_count();printf("[USB] configured devices %d\n",n);for(int i=0;i<n;i++){char name[40];if(!hal_usb_get_device_info(i,0,0,name,sizeof(name)))printf("  %d %s\n",i,name);}usb_hid_print_stats();}
static void gpu_triangle(void){if(!gpu_ok){printf("[V3D] self-test did not enable accelerator\n");return;}int r=v3d_triangle(12,12,116,22,64,116,0xffe6e6e6,0xff353535,triangle,128*128);printf("[V3D] hardware triangle result %d\n",r);if(!r)pi_screen_triangle(triangle,128);}
/* Staged diagnostics: don't let an unvalidated peripheral prevent other tests. */
static int gpu_tried, usb_tried, wifi_tried;
int pi_gpu_selftest(void) {
    if(gpu_tried)return pi_gpu_ready()?0:-1;
    gpu_tried=1;
    printf("[STAGE] GPU begin (CPU0, no exclusive lock)\n");
    struct v3d_platform v={.registers=(void *)0x3fc00000u,.dma_address=pi_dma_address,.dma_clean=pi_dma_clean,.dma_invalidate=pi_dma_invalidate,.time_us=pi_gpu_time,.enable_qpu=pi_enable_qpu,.log=printf};
    printf("[STAGE] v3d_probe entry\n");
    int r=v3d_probe(&v);
    gpu_ok=r==0&&v3d_available();
    printf("[GPU] probe rc=%d %s\n",r,gpu_ok?"PASS":"FAIL");
    return gpu_ok?0:(r?r:-1);
}
static void probe_gpu(void){if(!pi_gpu_selftest())gpu_triangle();else printf("[GPU] unavailable; CPU fallback\n");}
static void probe_usb(void) {
    if(usb_tried){usb_list();return;}
    usb_tried=1;
    printf("[STAGE] USB begin\n");
    int r=hal_usb_init();usb_ok=r==0;pi_usb_ok=usb_ok;
    printf("[USB] init rc=%d %s\n",r,usb_ok?"host ready; polling HID":"FAIL");
    if(usb_ok)usb_list();
}
static void probe_wifi(void) {
    if(wifi_ok){status();return;}
    wifi_tried=1;
    printf("[STAGE] SDIO/WLAN begin\n");
    if(pi_disk_ok&&fat32_file_size("/firmware/brcmfmac43436-sdio.bin")>0){wifi_ok=pi_wifi_init()==0;printf("[WIFI] firmware init %s\n",wifi_ok?"PASS":"FAIL");}
    else{printf("[WIFI] firmware/card unavailable; SDIO transport only\n");int r=sdio_arasan_init();int c=r<0?-1:sdio_cmd52_read(0,0);printf("[SDIO] result %d CCCR revision %d\n",r,c);if(!r)cyw43_probe_chip();sdio_arasan_shutdown();}
}
void pi_fault(uint64_t slot,uint64_t esr,uint64_t elr,uint64_t far,uint64_t el) {
    static volatile unsigned active;
    if(active)for(;;)asm volatile("wfe");
    active=1;
    printf("\n[FAULT] EL%u vector=%u ESR=%lx ELR=%lx FAR=%lx\n",(unsigned)(el>>2),(unsigned)slot,(unsigned long)esr,(unsigned long)elr,(unsigned long)far);
    printf("[FAULT] stopped; photograph these lines\n");
    for(;;)asm volatile("wfe");
}
void pi_main(void) {
    pi_uart_init();printf("\nVibeMach Desktop 0.2.2 (Pi single-core runtime)\n");
    uint32_t rev=pi_revision();printf("[BOARD] revision %08x\n",rev);
    if(!(rev&(1u<<23))||((rev>>4)&255)!=0x12u){printf("[BOARD] not a verified Zero 2 W; stopped before driver probes\n");return;}
    int cache_rc=pi_cache_enable();printf("[MMU] selective cache rc=%d\n",cache_rc);
    pi_rng_start();
    pi_screen_init();printf("VibeMach Desktop 0.2.2 | Zero 2 W (HDMI + UART)\n");
    printf("[BOARD] verified revision %08x\n",rev);
    printf("[CONSOLE] %s | HDMI %ux%u | MMU/cache %s\n",pi_screen_mode(),pi_w,pi_h,pi_cache_active?"ON":"OFF");
    unsigned long el,sctlr,daif;asm volatile("mrs %0,CurrentEL":"=r"(el));asm volatile("mrs %0,daif":"=r"(daif));
    if(el==8)asm volatile("mrs %0,sctlr_el2":"=r"(sctlr));else asm volatile("mrs %0,sctlr_el1":"=r"(sctlr));
    printf("[BOOT] EL%u SCTLR=%lx DAIF=%lx mode=%u\n",(unsigned)(el>>2),sctlr,daif,(unsigned)PI_DIAG_MODE);
    /* The non-atomic V3D path is valid only on CPU0 with all asynchronous exceptions masked. */
    if((daif&0x3c0)!=0x3c0){printf("[BOOT] unsafe interrupt state; stopped\n");return;}
#if PI_DIAG_MODE == 1
    probe_gpu();
    probe_usb();
#elif PI_DIAG_MODE == 0
    printf("[BOOT] GPU and SDIO deferred; use gpu and sdio commands\n");
    probe_usb();
#else
    printf("[BOOT] UART-only safe mode; all hardware probes deferred\n");
#endif
    printf("[STAGE] SDHOST/FAT32 begin\n");
    pi_disk_ok=hal_blk_init()==0&&fat32_init()==0;
    printf("[STORAGE] %s\n",pi_disk_ok?"FAT32 mounted":"unavailable; desktop still available");
    if(pi_disk_ok&&fat32_is_dir("/VIBEDATA")!=1)printf("[STORAGE] create VIBEDATA on host before saving\n");
    /* Hold space during initial USB enumeration to stay in recovery console. */
    int recovery=0;for(unsigned i=0;i<150;i++){int c=input_char();if(c==' '||c==27)recovery=1;sleep_ms(10);}
    if(!recovery&&pi_fb){printf("[DESKTOP] starting; ESC returns to console\n");int rc=pi_desktop();printf("[DESKTOP] ended rc=%d\n",rc);}
    printf("Commands: desktop, status, usb, mouse, gpu, sdio, scan, join, leave, console, scrolltest, perf, rng-test, ssh-on, ssh-off, help\n");
    for(;;){char cmd[32];printf("pi> ");if(line_read(cmd,sizeof(cmd),0)<0)continue;
        if(!strcmp(cmd,"desktop")){int r=pi_desktop();printf("Desktop returned %d\n",r);}
        else if(!strcmp(cmd,"status"))status();
        else if(!strcmp(cmd,"usb"))probe_usb();
        else if(!strcmp(cmd,"mouse")){mouse_log=!mouse_log;printf("Mouse reports %s\n",mouse_log?"on":"off");}
        else if(!strcmp(cmd,"gpu"))probe_gpu();
        else if(!strcmp(cmd,"sdio"))probe_wifi();
        else if(!strcmp(cmd,"scan"))scan_wifi();
        else if(!strcmp(cmd,"join"))join_wifi();
        else if(!strcmp(cmd,"leave")){if(cyw43_available()){int r=pi_wifi_leave();printf("[WIFI] disconnect %d\n",r);}else printf("[WIFI] unavailable\n");}
        else if(!strcmp(cmd,"perf")||!strcmp(cmd,"rng-test")||!strcmp(cmd,"ssh-on")||!strcmp(cmd,"ssh-off")||!strcmp(cmd,"ssh-fingerprint")){char out[256];pi_command(cmd,out,sizeof(out),0);printf("%s",out);}
        else if(!strcmp(cmd,"console"))printf("[CONSOLE] %s | scrolls=%u pan failures=%u UART dropped=%u\n",pi_screen_mode(),pi_screen_scrolls(),pi_screen_pan_failures(),pi_uart_dropped());
        else if(!strcmp(cmd,"scrolltest")){uint32_t t=hal_get_time_us();for(unsigned i=0;i<80;i++)printf("[SCROLL] line %u / 80 | ABC abc 0123456789\n",i+1);printf("[SCROLL] 80 lines: %u ms | %s\n",(hal_get_time_us()-t)/1000,pi_screen_mode());}
        else if(!strcmp(cmd,"help"))printf("desktop status usb mouse gpu sdio scan join leave console scrolltest perf rng-test ssh-on ssh-off ssh-fingerprint help\n");
        else if(cmd[0])printf("Unknown command\n");
    }
}
