#define VB_NAME "BCM2837 Pi Zero 2 W"
static void vb_irq_init(uintptr_t dtb){(void)dtb;}
static long vb_start(unsigned cpu,uintptr_t entry){pi_release_cpu(cpu,entry);return 0;}
static void vb_complete(uint64_t token){(void)token;}
static int vb_claim(uint64_t *out){
    *out=0;
    uint64_t mpidr;
    asm volatile("mrs %0,mpidr_el1" : "=r"(mpidr));
    unsigned cpu = (unsigned)mpidr & 3u;
    unsigned pending = pi_local_pending(cpu);
    if (pending & PI_TIMER_NS_IRQ) {
        vb_timer_stop();
        return 30;
    }
    if (pending & PI_MAILBOX_ZERO_IRQ) {
        pi_ack_ipi(cpu);
        return 1;
    }
    if (cpu == 0 && vb_pi_input.irq()) return VB_PI_USB_IRQ;
    return 1023;
}
