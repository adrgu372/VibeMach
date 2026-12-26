#ifndef VM_TARGET_PI
#include "qemu.inc"
#endif
static void vb_write(char c){
#ifdef VM_TARGET_PI
    /* Cortex-A53 exclusive accesses to RAM are not permitted while
       translation is disabled (Device attributes). No lock or queue
       operation must run on this pre-MMU UART path. */
    uint64_t control;
    asm volatile("mrs %0,sctlr_el1" : "=r"(control));
    if(control&1u)vb_pi_display.console_char((unsigned char)c);
    /* HDMI remains usable even if an unconnected UART TX stalls. */
    unsigned limit=100000;while((REG(UART+0x18)&(1u<<5))&&--limit){}if(limit)REG(UART)=c;
#else
    while(REG(UART+0x18)&(1u<<5)){}REG(UART)=c;
#endif
}
/* Accessed under the scheduler lock, like the USB console queue. */
static int vb_ready(void) {
    if (!(REG(UART + 0x18) & (1u << 4))) return 1;
#ifdef VM_TARGET_PI
    return vb_pi_console_input_enabled() && vb_pi_input.console_pending();
#else
    return 0;
#endif
}

static int vb_read(void) {
    if (!(REG(UART + 0x18) & (1u << 4))) return (unsigned char)REG(UART);
#ifdef VM_TARGET_PI
    if (vb_pi_console_input_enabled()) return vb_pi_input.getchar();
#endif
    return -1;
}
static void vb_console_init(void){
#ifdef VM_TARGET_PI
    pi_console_pins();
    REG(UART+0x30)=0;REG(UART+0x24)=26;REG(UART+0x28)=3; /* 48 MHz, 115200 baud */
#else
    REG(UART+0x30)=0;REG(UART+0x24)=13;REG(UART+0x28)=1;
#endif
    REG(UART+0x2c)=0x60;REG(UART+0x30)=0x301;
}
static uint64_t vb_counter(void){uint64_t t;
#ifdef VM_TARGET_PI
    asm volatile("isb; mrs %0,cntpct_el0":"=r"(t));
#else
    asm volatile("isb; mrs %0,cntvct_el0":"=r"(t));
#endif
    return t;
}
static void vb_timer_stop(void){
#ifdef VM_TARGET_PI
    asm volatile("msr cntp_ctl_el0,xzr; isb":::"memory");
#else
    asm volatile("msr cntv_ctl_el0,xzr; isb":::"memory");
#endif
}
static void vb_irq_cpu(unsigned cpu) {
    vb_timer_stop();
#ifdef VM_TARGET_PI
    pi_local_init(cpu);
#else
    if(gic_version==3){gic3_cpu(cpu);return;}
    REG(GICC)=0;REG(GICD+0x180)=1u<<27;REG(GICD+0x280)=1u<<27;
    *(volatile uint8_t *)(GICD+0x400+27)=0x80;
    *(volatile uint8_t *)(GICD+0x400+1)=0x40;
    REG(GICD+0x100)=(1u<<27)|(1u<<1);REG(GICC+4)=0xff;REG(GICC+8)=0;REG(GICC)=1;
    asm volatile("dsb sy; isb":::"memory");
#endif
}
static void vb_ipi(unsigned mask) {
#ifdef VM_TARGET_PI
    pi_send_ipi(mask);
#else
    asm volatile("dsb ishst":::"memory");
    if(gic_version==3){
        uint64_t sgi=(UINT64_C(1)<<24)|(mask&15u);
        asm volatile("msr ICC_SGI1R_EL1,%0; isb"::"r"(sgi):"memory");
    }else REG(GICD+0xf00)=(mask<<16)|1;
    asm volatile("dsb sy":::"memory");
#endif
}
static void vb_timer_arm(uint64_t interval) {
    uint64_t enable = 1;
#ifdef VM_TARGET_PI
    asm volatile("msr cntp_tval_el0,%0; msr cntp_ctl_el0,%1; isb"
                 :: "r"(interval), "r"(enable) : "memory");
#else
    asm volatile("msr cntv_tval_el0,%0; msr cntv_ctl_el0,%1; isb"
                 :: "r"(interval), "r"(enable) : "memory");
#endif
}

static uint64_t vb_rate(void){uint64_t hz;asm volatile("mrs %0,cntfrq_el0":"=r"(hz));return hz;}
static void vb_idle(void){asm volatile("wfi":::"memory");}
#ifdef VM_TARGET_PI
#include "pi.inc"
#endif
static void vb_power(unsigned reboot){
#ifdef VM_TARGET_PI
    vb_pi_write_text(reboot?"[PI] reboot via PM watchdog\n":"[PI] power off via PM watchdog halt\n");
    uint32_t start=hal_get_time_us();
    while(hal_get_time_us()-start<20000u){}
    pi_pm_reset(!reboot);
#else
    psci(reboot?0x84000009u:0x84000008u,0,0,0);
#endif
}
const struct vb_ops bios={
    .magic=VB_MAGIC,.major=VB_MAJOR,.minor=0,.bytes=sizeof(struct vb_ops),.name=VB_NAME,
    .console_init=vb_console_init,.console_write=vb_write,.console_ready=vb_ready,.console_read=vb_read,
    .counter=vb_counter,.frequency=vb_rate,.timer_stop=vb_timer_stop,.timer_arm=vb_timer_arm,
    .irq_init=vb_irq_init,.irq_cpu=vb_irq_cpu,.ipi=vb_ipi,.claim=vb_claim,.complete=vb_complete,
    .idle=vb_idle,.cpu_start=vb_start,.power=vb_power
};
