#ifndef PI_DESKTOP_PLATFORM_H
#define PI_DESKTOP_PLATFORM_H
#include <stddef.h>
#include <stdint.h>
extern int pi_graphical,pi_disk_ok,pi_wifi_attempted,pi_net_busy,pi_usb_ok;
extern int pi_cache_active,pi_wifi_last_rc;
extern unsigned pi_perf_input_us,pi_perf_draw_us,pi_perf_pixels,pi_perf_net_us;
extern unsigned pi_perf_draw_peak_us,pi_perf_input_peak_us,pi_perf_net_peak_us;
int pi_gpu_ready(void);
int pi_gpu_selftest(void);
uint32_t hal_get_time_us(void);
extern uint32_t *pi_fb;extern unsigned pi_w,pi_h,pi_pitch,pi_vh;
int pi_desktop(void);
void pi_desktop_service(void);
int pi_wifi_init(void);
int pi_wifi_join(const char*,const char*);
int pi_wifi_leave(void);
void pi_net_service(void);
int pi_ssh_enable(void);
void pi_ssh_disable(void);
int pi_ssh_state(void);
void pi_ssh_poll(void);
void pi_ssh_fingerprint(char *out,unsigned cap);
int pi_command(const char *cmd,char *out,unsigned cap,int remote);
void pi_input_reset(void);
uint64_t hal_timer_get_ticks(void);
void net_reset_tcp(void);
#endif
