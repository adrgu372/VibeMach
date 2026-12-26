#define GICD 0x08000000UL
#define GICC 0x08010000UL
#ifndef VM_TARGET_PI
static long psci(uint64_t fn,uint64_t a,uint64_t b,uint64_t c){register uint64_t x0 asm("x0")=fn,x1 asm("x1")=a,x2 asm("x2")=b,x3 asm("x3")=c;asm volatile("hvc #0":"+r"(x0),"+r"(x1),"+r"(x2),"+r"(x3)::"memory");return (long)x0;}
#endif
/* QEMU virt can expose either GICv2 or v3. Discover the interface in the
 * supplied DTB before accessing the controller. QEMU virt uses Aff0=CPU index. */
#define GICR_BASE 0x080a0000UL
#define GICR_STRIDE 0x20000UL
static unsigned gic_version;
static void gic_detect(uintptr_t dtb){
    struct fdt_view view;
    if(dtb<QEMU_RAM_BASE||dtb>=QEMU_RAM_LIMIT||(dtb&7))fail("bad GIC DTB address");
    size_t cap=QEMU_RAM_LIMIT-dtb;if(cap>QEMU_DTB_LIMIT)cap=QEMU_DTB_LIMIT;
    if(fdt_open(&view,(const void*)dtb,cap))fail("bad GIC DTB");
    struct fdt_cursor cursor={.view=&view};struct fdt_event event;
    int rc;
    while((rc=fdt_next(&cursor,&event))>0){
        if(event.type!=FDT_PROPERTY||!fdt_eq(event.name,"compatible"))continue;
        if(fdt_string_has(&event,"arm,gic-v3")==1)gic_version=3;
        else if(fdt_string_has(&event,"arm,cortex-a15-gic")==1)gic_version=2;
    }
    if(rc<0||!gic_version)fail("unsupported QEMU interrupt controller");
}
static void gic_dist_wait(void){
    uint64_t start=vb_counter();
    while(REG(GICD)&(1u<<31))if(vb_counter()-start>vb_rate())fail("GIC distributor timeout");
}
static void gic_dist(void){
    REG(GICD)=0;
    if(gic_version==3){
        gic_dist_wait();
        REG(GICD)=1u<<4; /* Affinity routing, non-secure Group 1. */
        gic_dist_wait();
        REG(GICD)=(1u<<4)|(1u<<1);
        gic_dist_wait();
    }else REG(GICD)=1;
    asm volatile("dsb sy":::"memory");
}
static void gic3_cpu(unsigned cpu){
    uintptr_t redist=GICR_BASE+cpu*GICR_STRIDE,sgi=redist+0x10000;
    uint64_t typer=*(volatile uint64_t*)(redist+8);
    if((typer>>32)!=cpu)fail("GIC redistributor affinity");
    REG(redist+0x14)&=~(1u<<1);
    uint64_t start=vb_counter();
    while(REG(redist+0x14)&(1u<<2))if(vb_counter()-start>vb_rate())fail("GIC redistributor wake");
    REG(sgi+0x180)=~0u;REG(sgi+0x280)=~0u;
    REG(sgi+0x80)=~0u; /* SGI/PPI Group 1 */
    *(volatile uint8_t*)(sgi+0x400+27)=0x80;
    *(volatile uint8_t*)(sgi+0x400+1)=0x40;
    REG(sgi+0x100)=(1u<<27)|(1u<<1);
    asm volatile("dsb sy":::"memory");
    uint64_t sre;
    asm volatile("mrs %0, ICC_SRE_EL1":"=r"(sre));
    sre|=1;asm volatile("msr ICC_SRE_EL1,%0; isb"::"r"(sre):"memory");
    asm volatile("mrs %0, ICC_SRE_EL1":"=r"(sre));
    if(!(sre&1))fail("GIC system-register interface");
    uint64_t pmr=0xff,one=1;
    asm volatile("msr ICC_PMR_EL1,%0; msr ICC_BPR1_EL1,xzr; msr ICC_CTLR_EL1,xzr; msr ICC_IGRPEN1_EL1,%1; isb"::"r"(pmr),"r"(one):"memory");
}
static void gic_block_enable(uint32_t id,uint32_t is_edge) {
    if(id<32 || id>=1020)fail("invalid SPI");
    /* Register the discovered SPI, routed to the filesystem worker on CPU 0. */
    unsigned bank = (id / 32) * 4;
    unsigned config = GICD + 0xc00 + (id / 16) * 4;
    unsigned edge = 2u << ((id % 16) * 2);
    REG(config) = (REG(config) & ~edge) | (is_edge ? edge : 0);
    if(gic_version==3){
        REG(GICD+0x80+bank)|=1u<<(id%32);
        *(volatile uint64_t*)(GICD+0x6000+8u*id)=0; /* CPU 0 */
    }else *(volatile uint8_t *)(GICD + 0x800 + id) = 1;
    *(volatile uint8_t *)(GICD + 0x400 + id) = 0x60;
    REG(GICD + 0x100 + bank) = 1u << (id % 32);
    asm volatile("dsb sy":::"memory");
}


static int vb_claim(uint64_t *out){
    uint64_t token;
    if(gic_version==3)asm volatile("mrs %0,ICC_IAR1_EL1":"=r"(token));
    else token=REG(GICC+0xc);
    unsigned id=(unsigned)token&(gic_version==3?0xffffffu:1023u);
    if (id == 27) vb_timer_stop();
    *out=token;
    return id==27?30:(int)id;
}
static void vb_complete(uint64_t token){
    unsigned id=(unsigned)token&(gic_version==3?0xffffffu:1023u);
    if (id < 1020) {
        if(gic_version==3)asm volatile("dsb sy; msr ICC_EOIR1_EL1,%0; isb"::"r"(token):"memory");
        else REG(GICC + 0x10) = (uint32_t)token;
        asm volatile("dsb sy":::"memory");
    }
}
static void vb_irq_init(uintptr_t dtb){gic_detect(dtb);gic_dist();}
static long vb_start(unsigned cpu,uintptr_t entry){return psci(0xc4000003,cpu,entry,cpu);}
#define VB_NAME "QEMU virt AArch64"
