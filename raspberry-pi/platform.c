#include "pi.h"
#include "platform.h"
#include "hal/hal.h"
#include "fat32.h"
#include "cyw43.h"
#include "dhcp.h"
#include "net.h"
#include "printf.h"
#include "string.h"
#include "vibe/libc.h"
int pi_disk_ok,pi_wifi_attempted,pi_net_busy,pi_usb_ok,pi_wifi_last_rc;
unsigned pi_perf_input_us,pi_perf_draw_us,pi_perf_pixels,pi_perf_net_us;
unsigned pi_perf_draw_peak_us,pi_perf_input_peak_us,pi_perf_net_peak_us;
static uint64_t counter(void){uint64_t c;asm volatile("mrs %0,cntpct_el0":"=r"(c));return c;}
static uint64_t frequency(void){uint64_t c;asm volatile("mrs %0,cntfrq_el0":"=r"(c));return c;}
uint64_t hal_timer_get_ticks(void){return counter()/(frequency()/100);}
void led_toggle(void){}
int pi_wifi_init(void){if(cyw43_available())return 0;if(pi_net_busy)return -16;if(pi_wifi_attempted)return pi_wifi_last_rc?pi_wifi_last_rc:-5;if(!pi_disk_ok)return -19;pi_wifi_attempted=1;pi_net_busy=1;int r=cyw43_init();pi_wifi_last_rc=r;if(!r){net_register_driver(&cyw43_net_driver);net_set_config(0,0,0,0);}pi_net_busy=0;return r;}
int pi_wifi_join(const char *s,const char *p){if(pi_net_busy||!cyw43_available())return -1;pi_ssh_disable();dhcp_clear();net_reset_tcp();pi_net_busy=1;int r=cyw43_connect(s,p);if(r){dhcp_clear();cyw43_disconnect();}pi_net_busy=0;return r;}
int pi_wifi_leave(void){if(pi_net_busy)return -1;pi_ssh_disable();net_reset_tcp();dhcp_clear();pi_net_busy=1;int r=cyw43_disconnect();pi_net_busy=0;return r;}
void pi_net_service(void){static uint32_t last;uint32_t now=hal_get_time_us();if(pi_net_busy||!cyw43_available())return;if(pi_graphical&&(uint32_t)(now-last)<10000)return;last=now;pi_net_busy=1;net_poll_budget(pi_graphical?4:16);if(cyw43_link_state()!=WIFI_STATE_CONNECTED&&net_get_ip())dhcp_clear();pi_net_busy=0;pi_ssh_poll();pi_perf_net_us=hal_get_time_us()-now;if(pi_perf_net_us>pi_perf_net_peak_us)pi_perf_net_peak_us=pi_perf_net_us;}
int pi_command(const char *cmd,char *out,unsigned cap,int remote){
 if(!strcmp(cmd,"help")){vibe_snprintf(out,cap,"help status uptime ip usb storage perf ssh-fingerprint%s\n",remote?"":" wifi-init gpu-test perf-reset rng-test ssh-on ssh-off");return 0;}
 if(!strcmp(cmd,"status")){vibe_snprintf(out,cap,"VibeMach Desktop 0.2.2 | CPU0 | HDMI %ux%u\nSDHOST/FAT32: %s | WLAN: %s | SSH: %s\n",pi_w,pi_h,pi_disk_ok?"mounted":"unavailable",cyw43_available()?"ready":"unavailable",pi_ssh_state()?"listening/session":"off");return 0;}
 if(!strcmp(cmd,"perf")){vibe_snprintf(out,cap,"HDMI %ux%u | MMU/cache %s | V3D self-test %s\nLast draw: %u us, %u pixels; USB/input %u us; network %u us\nPeak draw/input/network: %u / %u / %u us\n",pi_w,pi_h,pi_cache_active?"ON":"OFF",pi_gpu_ready()?"PASS":"not ready",pi_perf_draw_us,pi_perf_pixels,pi_perf_input_us,pi_perf_net_us,pi_perf_draw_peak_us,pi_perf_input_peak_us,pi_perf_net_peak_us);return 0;}
 if(!remote&&!strcmp(cmd,"perf-reset")){pi_perf_draw_peak_us=pi_perf_input_peak_us=pi_perf_net_peak_us=0;vibe_snprintf(out,cap,"Performance peaks reset.\n");return 0;}
 if(!strcmp(cmd,"uptime")){vibe_snprintf(out,cap,"%llu seconds\n",(unsigned long long)(hal_timer_get_ticks()/100));return 0;}
 if(!strcmp(cmd,"ip")){uint32_t ip=net_get_ip();vibe_snprintf(out,cap,"IPv4: %u.%u.%u.%u\n",ip>>24,(ip>>16)&255,(ip>>8)&255,ip&255);return 0;}
 if(!strcmp(cmd,"usb")){vibe_snprintf(out,cap,"USB configured devices: %d\n",pi_usb_ok?hal_usb_get_device_count():0);return 0;}
 if(!strcmp(cmd,"storage")){vibe_snprintf(out,cap,"FAT32: %s; /disk maps to /VIBEDATA\n",pi_disk_ok?"mounted":"unavailable");return 0;}
 if(!strcmp(cmd,"ssh-fingerprint")){pi_ssh_fingerprint(out,cap);return 0;}
 if(!remote&&!strcmp(cmd,"gpu-test")){uint32_t t=hal_get_time_us();int rc=pi_gpu_selftest();vibe_snprintf(out,cap,"V3D offscreen self-test: %s (%d), %u ms. Compositor remains CPU.\n",rc?"FAIL":"PASS",rc,(hal_get_time_us()-t)/1000);return rc?1:0;}
 if(!remote&&!strcmp(cmd,"wifi-init")){int r=pi_wifi_init();vibe_snprintf(out,cap,"Wi-Fi init rc=%d\n",r);return r?1:0;}
 if(!remote&&!strcmp(cmd,"rng-test"))return pi_rng_test(out,cap)?1:0;
 if(!remote&&!strcmp(cmd,"ssh-on")){int r=pi_ssh_enable();static const char *why[]={"listening on port 22; key only","network busy","no DHCP address","Wi-Fi link not connected","SHA256 self-test failed","authorized_keys missing/unreadable/invalid","hostseed.bin missing/unreadable/invalid","hardware RNG failed; run rng-test","TCP port 22 unavailable"};unsigned idx=r<=0&&r>=-8?(unsigned)(-r):8;if(r==-7)vibe_snprintf(out,cap,"SSH rc=%d: %s\nRNG: %s\n",r,why[idx],pi_rng_error());else vibe_snprintf(out,cap,"SSH rc=%d: %s\n",r,why[idx]);return r?1:0;}
 if(!remote&&!strcmp(cmd,"ssh-off")){pi_ssh_disable();vibe_snprintf(out,cap,"SSH stopped\n");return 0;}
 vibe_snprintf(out,cap,"Unknown/unsupported command. Type help.\n");return 127;
}
