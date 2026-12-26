/* SPDX-License-Identifier: GPL-3.0-only */
#include "../sched.h"
#include "../pi-platform.h"
#include "abi.h"
#include "pi-drivers.h"
#include "vm-pi-driver.h"
#define REG(a) (*(volatile uint32_t *)(uintptr_t)(a))
#define UART PI_UART_BASE
static void vb_write(char);
static void vb_pi_write_text(const char *s){while(*s)vb_write(*s++);}
/* BCM2835/BCM2710 PM watchdog block. Linux resets through these registers;
 * setting the RSTS halt partition (0x555) before the watchdog reset makes
 * bootcode.bin stop instead of rebooting, which is the Raspberry Pi
 * software power-off path. */
#define PI_PM_RSTC UINT64_C(0x3f10001c)
#define PI_PM_RSTS UINT64_C(0x3f100020)
#define PI_PM_WDOG UINT64_C(0x3f100024)
#define PI_PM_PASSWORD UINT32_C(0x5a000000)
static void pi_pm_reset(int halt){
    volatile uint32_t *rstc=(volatile uint32_t *)(uintptr_t)PI_PM_RSTC;
    volatile uint32_t *rsts=(volatile uint32_t *)(uintptr_t)PI_PM_RSTS;
    volatile uint32_t *wdog=(volatile uint32_t *)(uintptr_t)PI_PM_WDOG;
    if(halt){*rsts=*rsts|PI_PM_PASSWORD|0x555u;asm volatile("dsb sy":::"memory");}
    *wdog=PI_PM_PASSWORD|10u;
    uint32_t val=*rstc;
    val=(val&0xffffffcfu)|PI_PM_PASSWORD|0x20u;
    *rstc=val;
    asm volatile("dsb sy":::"memory");
    for(;;)asm volatile("wfe":::"memory");
}

#include "arm64.inc"
