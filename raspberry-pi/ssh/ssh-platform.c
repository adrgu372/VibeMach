#include "ssh-platform.h"
#include "pi.h"
#include "hal/hal.h"
#include "fat32.h"
#include "dhcp.h"
#include "monocypher.h"
#include "rng-core.h"
/* BCM2837 hardware RNG, CPU0 only. Device mappings and barriers make the
 * peripheral accesses ordered with and without the selective EL2 MMU. */
static struct rng_state hardware_rng;
static uint32_t rng_read_reg(unsigned off){
    asm volatile("dsb sy":::"memory");
    uint32_t v=REG(0x3f104000u+off);
    asm volatile("dsb sy":::"memory");return v;
}
static void rng_write_reg(unsigned off,uint32_t v){
    asm volatile("dsb sy":::"memory");REG(0x3f104000u+off)=v;
    asm volatile("dsb sy":::"memory");
}
static void rng_pause(void){sleep_ms(1);}
static const struct rng_io rng_ops={rng_read_reg,rng_write_reg,hal_get_time_us,rng_pause,crypto_wipe};
void pi_rng_start(void){rng_begin(&hardware_rng,&rng_ops);}
int ssh_random(void *dst,unsigned len){return rng_get(&hardware_rng,&rng_ops,dst,len);}
const char *pi_rng_error(void){switch(hardware_rng.rc){
 case RNG_TIMEOUT:return "FIFO empty (timeout; retry without reboot)";
 case RNG_REPEAT:return "repeated hardware word (health fault; reboot required)";
 case RNG_DISABLED:return "RNG control enable bit not set";
 case RNG_ARG:return "invalid entropy request";
 default:return "OK";
}}
int pi_rng_test(char *out,unsigned cap){
    uint8_t sample[32];int r=ssh_random(sample,sizeof(sample));crypto_wipe(sample,sizeof(sample));
    vibe_snprintf(out,cap,"RNG %s rc=%d: %s\nCTRL=%08x STATUS=%08x FIFO=%u\nAccepted words=%u wait=%u ms\n",r?"FAIL":"PASS",r,pi_rng_error(),hardware_rng.ctrl,hardware_rng.status,hardware_rng.status>>24,hardware_rng.words,hardware_rng.wait_us/1000);return r;
}
void ssh_log(const char *s){while(*s)pi_putc(*s++);}
void ssh_yield(void){net_poll();if(cyw43_link_state()!=WIFI_STATE_CONNECTED&&net_get_ip())dhcp_clear();pi_desktop_service();sleep_ms(1);}
int ssh_readfile(const char *path,uint8_t *buf,unsigned cap){if(!pi_disk_ok)return -1;int n=fat32_file_size(path);if(n<0||(unsigned)n>cap)return -1;return fat32_read_file(path,buf,(size_t)n)==n?n:-1;}
