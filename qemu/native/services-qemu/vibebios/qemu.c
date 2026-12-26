/* SPDX-License-Identifier: GPL-3.0-only */
#include "platform.h"
#include "qemu-platform.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
static uintptr_t uart_mmio=QEMU_UART_BASE;
#define UART uart_mmio
static uintptr_t rtc_mmio;
static uint64_t vb_counter(void);
static uint64_t vb_rate(void);
static void vb_timer_stop(void);
static void vb_write(char);
static void fail(const char *) __attribute__((noreturn));
#include "arm64.inc"
static void fail(const char *reason){
    const char *tag="[VibeBIOS] FAIL ";
    while(*tag)vb_write(*tag++);
    while(*reason)vb_write(*reason++);
    vb_write('\n');
    vb_power(0);
    for(;;)asm volatile("wfe":::"memory");
}
static int serial_bind(uint64_t a){
    if(a!=QEMU_UART_BASE)return -19;
    uart_mmio=(uintptr_t)a;return 0;
}
static int rtc_bind(uint64_t a){
    if(a!=QEMU_RTC_BASE)return -19;
    rtc_mmio=(uintptr_t)a;return 0;
}
static uint64_t rtc_seconds(void){return rtc_mmio?REG(rtc_mmio):0;}
const struct vb_devices_v1 bios_devices={
    VB_MAGIC,1,0,sizeof(struct vb_devices_v1),
    serial_bind,rtc_bind,rtc_seconds,gic_block_enable
};
