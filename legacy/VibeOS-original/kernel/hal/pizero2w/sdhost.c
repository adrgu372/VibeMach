/*
 * VibeOS SDHOST driver for Raspberry Pi Zero 2W
 *
 * The SD card normally lives on the Arasan SDHCI controller (emmc.c), but
 * that controller is also the only path to the CYW43439 WiFi chip (SDIO on
 * GPIO 34-39). To free Arasan for WiFi, the card moves to the BCM2835 SDHOST
 * controller at 0x3F202000 (GPIO 48-53 ALT0), like Linux does by default.
 * If SDHOST init fails we fall back to the Arasan driver (WiFi unavailable).
 *
 * Register layout from the publicly documented BCM2835 SDHOST interface.
 */

#include "../hal.h"
#include "../../printf.h"
#include "../../string.h"

#define BCM_PERIPH_BASE     0x3F000000
#define SDHOST_BASE         (BCM_PERIPH_BASE + 0x202000)
#define GPIO_BASE           (BCM_PERIPH_BASE + 0x200000)
#define MBOX_BASE           (BCM_PERIPH_BASE + 0xB880)

/* SDHOST registers */
#define SDCMD   0x00
#define SDARG   0x04
#define SDTOUT  0x08
#define SDCDIV  0x0C
#define SDRSP0  0x10
#define SDRSP1  0x14
#define SDRSP2  0x18
#define SDRSP3  0x1C
#define SDHSTS  0x20
#define SDVDD   0x30
#define SDEDM   0x34
#define SDHCFG  0x38
#define SDHBCT  0x3C
#define SDDATA  0x40
#define SDHBLC  0x50

#define SDCMD_NEW_FLAG      0x8000
#define SDCMD_FAIL_FLAG     0x4000
#define SDCMD_BUSYWAIT      0x800
#define SDCMD_NO_RESPONSE   0x400
#define SDCMD_LONG_RESPONSE 0x200
#define SDCMD_WRITE_CMD     0x80
#define SDCMD_READ_CMD      0x40

#define SDCDIV_MAX          0x7FF

#define SDHSTS_BUSY_IRPT    0x400
#define SDHSTS_BLOCK_IRPT   0x200
#define SDHSTS_REW_TIME_OUT 0x80
#define SDHSTS_CMD_TIME_OUT 0x40
#define SDHSTS_CRC16_ERROR  0x20
#define SDHSTS_CRC7_ERROR   0x10
#define SDHSTS_FIFO_ERROR   0x08
#define SDHSTS_ERROR_MASK   (SDHSTS_CMD_TIME_OUT | SDHSTS_REW_TIME_OUT | \
                             SDHSTS_CRC16_ERROR | SDHSTS_CRC7_ERROR | SDHSTS_FIFO_ERROR)

#define SDHCFG_BUSY_IRPT_EN  (1 << 10)
#define SDHCFG_SLOW_CARD     (1 << 3)
#define SDHCFG_WIDE_EXT_BUS  (1 << 2)
#define SDHCFG_WIDE_INT_BUS  (1 << 1)

#define SDEDM_FORCE_DATA_MODE (1 << 19)
#define SDEDM_FSM_MASK        0xF
#define SDEDM_FSM_IDENTMODE   0x0
#define SDEDM_FSM_DATAMODE    0x1
#define SDEDM_FSM_READWAIT    0x4
#define SDEDM_FSM_WRITESTART1 0xA

/* Command response/data flags for sh_cmd() */
#define SH_RSP_NONE   0
#define SH_RSP_48     1
#define SH_RSP_136    2
#define SH_RSP_BUSY   4
#define SH_DATA_READ  8
#define SH_DATA_WRITE 16

static inline uint32_t sh_read(uint32_t reg) {
    return *(volatile uint32_t *)(SDHOST_BASE + reg);
}

static inline void sh_write(uint32_t reg, uint32_t val) {
    *(volatile uint32_t *)(SDHOST_BASE + reg) = val;
}

static inline void mem_barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static void delay_us(uint32_t us) {
    uint32_t start = hal_get_time_us();
    while ((hal_get_time_us() - start) < us) {
        __asm__ volatile("nop");
    }
}

/* LED activity indicator (rate limited like emmc.c) */
extern void led_toggle(void);
extern uint64_t hal_timer_get_ticks(void);

static void disk_activity_led(void) {
    static uint64_t last_toggle = 0;
    uint64_t now = hal_timer_get_ticks();
    if (now - last_toggle >= 3) {
        led_toggle();
        last_toggle = now;
    }
}

static struct {
    int ready;
    int is_sdhc;
    uint32_t rca;
    uint32_t max_clk;
    uint32_t hcfg;
} sh_card;

/* --- VideoCore mailbox (own buffer; emmc.c has its own) --- */

#define MBOX_READ   0x00
#define MBOX_STATUS 0x18
#define MBOX_WRITE  0x20
#define MBOX_FULL   0x80000000
#define MBOX_EMPTY  0x40000000

static uint32_t __attribute__((aligned(16))) sh_prop[32];

static void cache_clean(const void *start, uint32_t len) {
    uintptr_t addr = (uintptr_t)start & ~63UL;
    uintptr_t end = (uintptr_t)start + len;
    while (addr < end) {
        __asm__ volatile("dc cvac, %0" : : "r"(addr) : "memory");
        addr += 64;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static void cache_invalidate(void *start, uint32_t len) {
    uintptr_t addr = (uintptr_t)start & ~63UL;
    uintptr_t end = (uintptr_t)start + len;
    while (addr < end) {
        __asm__ volatile("dc civac, %0" : : "r"(addr) : "memory");
        addr += 64;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

static int sh_mbox_call(void) {
    uint32_t addr = ((uint32_t)(uint64_t)sh_prop) | 0xC0000000;
    uint32_t start;

    cache_clean((void *)sh_prop, sizeof(sh_prop));
    mem_barrier();

    start = hal_get_time_us();
    while (*(volatile uint32_t *)(MBOX_BASE + MBOX_STATUS) & MBOX_FULL) {
        if (hal_get_time_us() - start > 1000000) return -1;
    }

    *(volatile uint32_t *)(MBOX_BASE + MBOX_WRITE) = (addr & ~0xFU) | 8;
    mem_barrier();

    start = hal_get_time_us();
    for (;;) {
        while (*(volatile uint32_t *)(MBOX_BASE + MBOX_STATUS) & MBOX_EMPTY) {
            if (hal_get_time_us() - start > 1000000) return -1;
        }
        mem_barrier();
        uint32_t resp = *(volatile uint32_t *)(MBOX_BASE + MBOX_READ);
        if ((resp & 0xF) == 8) break;
    }

    mem_barrier();
    cache_invalidate((void *)sh_prop, sizeof(sh_prop));
    return (sh_prop[1] == 0x80000000) ? 0 : -1;
}

static int sh_power_on(void) {
    sh_prop[0] = 32;
    sh_prop[1] = 0;
    sh_prop[2] = 0x00028001;  /* Set Power State */
    sh_prop[3] = 8;
    sh_prop[4] = 8;
    sh_prop[5] = 0;           /* device 0 = SD card */
    sh_prop[6] = 3;           /* on + wait */
    sh_prop[7] = 0;
    if (sh_mbox_call() < 0) return -1;
    return ((sh_prop[6] & 3) == 1) ? 0 : -1;
}

static uint32_t sh_query_vpu_clock(void) {
    sh_prop[0] = 32;
    sh_prop[1] = 0;
    sh_prop[2] = 0x00030002;  /* Get Clock Rate */
    sh_prop[3] = 8;
    sh_prop[4] = 4;
    sh_prop[5] = 4;           /* clock 4 = CORE/VPU (SDHOST parent) */
    sh_prop[6] = 0;
    sh_prop[7] = 0;
    if (sh_mbox_call() < 0 || sh_prop[6] == 0) {
        return 250000000;
    }
    return sh_prop[6];
}

/* --- Clock --- */

/*
 * SDCDIV holds (div - 2). In data mode the hardware normally uses only the
 * low 3 bits of the divider; SDHCFG_SLOW_CARD forces the full 11-bit divider
 * at all times so we can pick exact frequencies regardless of VPU clock.
 */
static void sh_set_clock(uint32_t target_hz) {
    uint32_t div = sh_card.max_clk / target_hz;
    if (sh_card.max_clk % target_hz) div++;
    if (div < 2) div = 2;
    div -= 2;
    if (div > SDCDIV_MAX) div = SDCDIV_MAX;
    sh_write(SDCDIV, div);
    delay_us(100);
}

/* --- Command engine --- */

static int sh_cmd(uint32_t cmd, uint32_t arg, uint32_t flags, uint32_t *resp) {
    uint32_t sdcmd, sdhsts;
    uint32_t start;

    /* Wait for any previous command to drain */
    start = hal_get_time_us();
    while (sh_read(SDCMD) & SDCMD_NEW_FLAG) {
        if (hal_get_time_us() - start > 100000) {
            printf("[SDHOST] Previous command stuck\n");
            return -1;
        }
    }

    /* Clear stale error flags */
    sdhsts = sh_read(SDHSTS);
    if (sdhsts & SDHSTS_ERROR_MASK) {
        sh_write(SDHSTS, sdhsts & SDHSTS_ERROR_MASK);
    }

    sdcmd = cmd & 0x3F;
    sdcmd |= SDCMD_NEW_FLAG;
    if (!(flags & (SH_RSP_48 | SH_RSP_136))) {
        sdcmd |= SDCMD_NO_RESPONSE;
    } else {
        if (flags & SH_RSP_136) sdcmd |= SDCMD_LONG_RESPONSE;
        if (flags & SH_RSP_BUSY) sdcmd |= SDCMD_BUSYWAIT;
    }
    if (flags & SH_DATA_READ) sdcmd |= SDCMD_READ_CMD;
    if (flags & SH_DATA_WRITE) sdcmd |= SDCMD_WRITE_CMD;

    sh_write(SDARG, arg);
    sh_write(SDCMD, sdcmd);

    start = hal_get_time_us();
    while (sh_read(SDCMD) & SDCMD_NEW_FLAG) {
        if (hal_get_time_us() - start > 500000) {
            printf("[SDHOST] CMD%u timeout\n", cmd);
            sh_write(SDHSTS, SDHSTS_ERROR_MASK);
            return -1;
        }
    }

    if (sh_read(SDCMD) & SDCMD_FAIL_FLAG) {
        sdhsts = sh_read(SDHSTS);
        sh_write(SDHSTS, sdhsts & SDHSTS_ERROR_MASK);
        /* Recover the FSM if it parked mid-transfer */
        uint32_t edm = sh_read(SDEDM);
        uint32_t fsm = edm & SDEDM_FSM_MASK;
        if (fsm == SDEDM_FSM_READWAIT || fsm == SDEDM_FSM_WRITESTART1) {
            sh_write(SDEDM, edm | SDEDM_FORCE_DATA_MODE);
        }
        return -1;
    }

    /* R1b: wait for the card to release DAT0 busy */
    if (flags & SH_RSP_BUSY) {
        start = hal_get_time_us();
        while (!(sh_read(SDHSTS) & SDHSTS_BUSY_IRPT)) {
            if (hal_get_time_us() - start > 500000) {
                printf("[SDHOST] CMD%u busy timeout\n", cmd);
                return -1;
            }
        }
        sh_write(SDHSTS, SDHSTS_BUSY_IRPT);
    }

    if (resp) {
        resp[0] = sh_read(SDRSP0);
        resp[1] = sh_read(SDRSP1);
        resp[2] = sh_read(SDRSP2);
        resp[3] = sh_read(SDRSP3);
    }

    return 0;
}

static int sh_app_cmd(uint32_t acmd, uint32_t arg, uint32_t flags, uint32_t *resp) {
    if (sh_cmd(55, sh_card.rca << 16, SH_RSP_48, NULL) < 0) return -1;
    return sh_cmd(acmd, arg, flags, resp);
}

/* --- PIO data transfer --- */

static int sh_wait_transfer_done(void) {
    uint32_t start = hal_get_time_us();
    for (;;) {
        uint32_t edm = sh_read(SDEDM);
        uint32_t fsm = edm & SDEDM_FSM_MASK;
        if (fsm == SDEDM_FSM_IDENTMODE || fsm == SDEDM_FSM_DATAMODE) break;
        if (fsm == SDEDM_FSM_READWAIT || fsm == SDEDM_FSM_WRITESTART1) {
            sh_write(SDEDM, edm | SDEDM_FORCE_DATA_MODE);
            break;
        }
        if (hal_get_time_us() - start > 1000000) {
            printf("[SDHOST] Transfer complete timeout (EDM=%x)\n", edm);
            return -1;
        }
    }
    uint32_t hsts = sh_read(SDHSTS);
    if (hsts & SDHSTS_ERROR_MASK) {
        sh_write(SDHSTS, hsts & SDHSTS_ERROR_MASK);
        return -1;
    }
    return 0;
}

static int sh_pio_read(uint32_t *buf, uint32_t blocks) {
    uint32_t words_left = blocks * 128;

    while (words_left) {
        uint32_t burst = words_left > 8 ? 8 : words_left;
        uint32_t start = hal_get_time_us();
        uint32_t edm, avail;
        for (;;) {
            edm = sh_read(SDEDM);
            avail = (edm >> 4) & 0x1F;
            if (avail >= burst) break;
            uint32_t fsm = edm & SDEDM_FSM_MASK;
            if (fsm != 0x2 /* READDATA */ && fsm != 0x4 /* READWAIT */ &&
                fsm != 0x5 /* READCRC */) {
                if (sh_read(SDHSTS) & SDHSTS_ERROR_MASK) return -1;
            }
            if (hal_get_time_us() - start > 1000000) {
                printf("[SDHOST] PIO read timeout (EDM=%x)\n", edm);
                return -1;
            }
        }
        if (avail > words_left) avail = words_left;
        for (uint32_t i = 0; i < avail; i++) {
            *buf++ = sh_read(SDDATA);
        }
        words_left -= avail;
    }

    return sh_wait_transfer_done();
}

static int sh_pio_write(const uint32_t *buf, uint32_t blocks) {
    uint32_t words_left = blocks * 128;

    while (words_left) {
        uint32_t burst = words_left > 8 ? 8 : words_left;
        uint32_t start = hal_get_time_us();
        uint32_t edm, space;
        for (;;) {
            edm = sh_read(SDEDM);
            space = 16 - ((edm >> 4) & 0x1F);
            if (space >= burst) break;
            uint32_t fsm = edm & SDEDM_FSM_MASK;
            if (fsm != 0x3 /* WRITEDATA */ && fsm != 0xA /* WRITESTART1 */ &&
                fsm != 0xB /* WRITESTART2 */) {
                if (sh_read(SDHSTS) & SDHSTS_ERROR_MASK) return -1;
            }
            if (hal_get_time_us() - start > 1000000) {
                printf("[SDHOST] PIO write timeout (EDM=%x)\n", edm);
                return -1;
            }
        }
        if (space > words_left) space = words_left;
        for (uint32_t i = 0; i < space; i++) {
            sh_write(SDDATA, *buf++);
        }
        words_left -= space;
    }

    return sh_wait_transfer_done();
}

/* --- Init --- */

static void sh_reset(void) {
    sh_write(SDVDD, 0);
    sh_write(SDCMD, 0);
    sh_write(SDARG, 0);
    sh_write(SDTOUT, 0xF00000);
    sh_write(SDCDIV, 0);
    sh_write(SDHSTS, 0x7F8);   /* write 1 to clear */
    sh_write(SDHCFG, 0);
    sh_write(SDHBCT, 0);
    sh_write(SDHBLC, 0);

    /* Limit FIFO thresholds (silicon bug workaround, as in Linux) */
    uint32_t edm = sh_read(SDEDM);
    edm &= ~((0x1F << 14) | (0x1F << 9));
    edm |= (4 << 14) | (4 << 9);
    sh_write(SDEDM, edm);

    delay_us(10000);
    sh_write(SDVDD, 1);
    delay_us(10000);

    /* BUSY_IRPT_EN must be set or the busy status bit never latches and
     * R1b commands (CMD7/CMD12) time out waiting for it (as in Linux). */
    sh_card.hcfg = SDHCFG_SLOW_CARD | SDHCFG_WIDE_INT_BUS | SDHCFG_BUSY_IRPT_EN;
    sh_write(SDHCFG, sh_card.hcfg);
    sh_write(SDCDIV, SDCDIV_MAX);
}

static int sdhost_init(void) {
    uint32_t resp[4];

    printf("[SDHOST] Initializing SD card on SDHOST controller...\n");

    memset(&sh_card, 0, sizeof(sh_card));

    /* GPIO 48-53 ALT0 = SDHOST (CLK, CMD, DAT0-3), pull-ups */
    for (int pin = 48; pin <= 53; pin++) {
        gpio_set_function(pin, GPIO_ALT0);
    }
    gpio_set_pull_mask(0x3F0000, 1, GPIO_PULL_UP);

    if (sh_power_on() < 0) {
        printf("[SDHOST] Power on failed\n");
        return -1;
    }

    sh_card.max_clk = sh_query_vpu_clock();
    printf("[SDHOST] VPU clock: %u Hz\n", sh_card.max_clk);

    sh_reset();
    sh_set_clock(400000);

    /* CMD0: go idle */
    if (sh_cmd(0, 0, SH_RSP_NONE, NULL) < 0) {
        printf("[SDHOST] CMD0 failed\n");
        return -1;
    }

    /* CMD8: voltage check */
    if (sh_cmd(8, 0x1AA, SH_RSP_48, resp) < 0) {
        printf("[SDHOST] CMD8 failed (SD v1 card?)\n");
    } else if ((resp[0] & 0xFFF) != 0x1AA) {
        printf("[SDHOST] CMD8 pattern mismatch: 0x%x\n", resp[0]);
        return -1;
    }

    /* ACMD41: init, poll ready */
    int timeout = 100;
    while (--timeout > 0) {
        if (sh_app_cmd(41, 0x40FF8000, SH_RSP_48, resp) < 0) {
            printf("[SDHOST] ACMD41 failed\n");
            return -1;
        }
        if (resp[0] & (1u << 31)) {
            sh_card.is_sdhc = (resp[0] >> 30) & 1;
            break;
        }
        delay_us(10000);
    }
    if (timeout == 0) {
        printf("[SDHOST] Card init timeout\n");
        return -1;
    }

    /* CMD2: CID */
    if (sh_cmd(2, 0, SH_RSP_136, resp) < 0) {
        printf("[SDHOST] CMD2 failed\n");
        return -1;
    }

    /* CMD3: RCA */
    if (sh_cmd(3, 0, SH_RSP_48, resp) < 0) {
        printf("[SDHOST] CMD3 failed\n");
        return -1;
    }
    sh_card.rca = (resp[0] >> 16) & 0xFFFF;

    /* CMD7: select card (R1b) */
    if (sh_cmd(7, sh_card.rca << 16, SH_RSP_48 | SH_RSP_BUSY, resp) < 0) {
        printf("[SDHOST] CMD7 failed\n");
        return -1;
    }

    if (!sh_card.is_sdhc) {
        if (sh_cmd(16, 512, SH_RSP_48, resp) < 0) {
            printf("[SDHOST] CMD16 failed\n");
            return -1;
        }
    }

    /* 4-bit bus */
    if (sh_app_cmd(6, 2, SH_RSP_48, resp) == 0) {
        sh_card.hcfg |= SDHCFG_WIDE_EXT_BUS;
        sh_write(SDHCFG, sh_card.hcfg);
    }

    /* 25 MHz data clock */
    sh_set_clock(25000000);

    sh_card.ready = 1;
    printf("[SDHOST] Card ready (SDHC=%d, RCA=0x%x, 4-bit, 25 MHz)\n",
           sh_card.is_sdhc, sh_card.rca);
    return 0;
}

/* --- Block API --- */

/* The FIFO is only 16 words deep (~5us of headroom at 25MHz/4-bit), so any IRQ
 * landing mid-PIO overruns it. Linux runs PIO with interrupts disabled. */
static uint32_t sh_irq_save(void) {
    uint32_t daif;
    __asm__ volatile("mrs %0, daif" : "=r"(daif));
    __asm__ volatile("msr daifset, #2" ::: "memory");
    return daif;
}

static void sh_irq_restore(uint32_t daif) {
    __asm__ volatile("msr daif, %0" :: "r"(daif) : "memory");
}

static int sh_read_blocks(uint32_t sector, void *buf, uint32_t count) {
    uint32_t addr = sh_card.is_sdhc ? sector : sector * 512;

    for (int attempt = 0; attempt < 3; attempt++) {
        sh_write(SDHBCT, 512);
        sh_write(SDHBLC, count);

        uint32_t daif = sh_irq_save();
        int r = sh_cmd(count == 1 ? 17 : 18, addr, SH_RSP_48 | SH_DATA_READ, NULL);
        if (r == 0) r = sh_pio_read((uint32_t *)buf, count);
        if (r == 0 && count > 1) r = sh_cmd(12, 0, SH_RSP_48 | SH_RSP_BUSY, NULL);
        sh_irq_restore(daif);
        if (r == 0) return 0;

        if (count > 1) sh_cmd(12, 0, SH_RSP_48 | SH_RSP_BUSY, NULL);
        sh_write(SDHSTS, 0x7F8);
        delay_us(1000);
    }
    return -1;
}

static int sh_write_blocks(uint32_t sector, const void *buf, uint32_t count) {
    uint32_t addr = sh_card.is_sdhc ? sector : sector * 512;

    for (int attempt = 0; attempt < 3; attempt++) {
        sh_write(SDHBCT, 512);
        sh_write(SDHBLC, count);

        uint32_t daif = sh_irq_save();
        int r = sh_cmd(count == 1 ? 24 : 25, addr, SH_RSP_48 | SH_DATA_WRITE, NULL);
        if (r == 0) r = sh_pio_write((const uint32_t *)buf, count);
        if (r == 0 && count > 1) r = sh_cmd(12, 0, SH_RSP_48 | SH_RSP_BUSY, NULL);
        sh_irq_restore(daif);
        if (r == 0) return 0;

        if (count > 1) sh_cmd(12, 0, SH_RSP_48 | SH_RSP_BUSY, NULL);
        sh_write(SDHSTS, 0x7F8);
        delay_us(1000);
    }
    return -1;
}

/* --- hal_blk_* with Arasan fallback --- */

extern int emmc_blk_init(void);
extern int emmc_blk_read(uint32_t sector, void *buf, uint32_t count);
extern int emmc_blk_write(uint32_t sector, const void *buf, uint32_t count);

static int use_arasan_fallback;

/* WiFi needs the Arasan controller; it's only free when SDHOST owns the card */
int sdhost_is_active(void) {
    return sh_card.ready && !use_arasan_fallback;
}

int hal_blk_init(void) {
    if (sdhost_init() == 0) {
        return 0;
    }
    printf("[SDHOST] Falling back to Arasan EMMC (WiFi will be unavailable)\n");
    use_arasan_fallback = 1;
    return emmc_blk_init();
}

int hal_blk_read(uint32_t sector, void *buf, uint32_t count) {
    if (use_arasan_fallback) return emmc_blk_read(sector, buf, count);
    if (!sh_card.ready || count == 0) return sh_card.ready ? 0 : -1;
    disk_activity_led();
    return sh_read_blocks(sector, buf, count);
}

int hal_blk_write(uint32_t sector, const void *buf, uint32_t count) {
    if (use_arasan_fallback) return emmc_blk_write(sector, buf, count);
    if (!sh_card.ready || count == 0) return sh_card.ready ? 0 : -1;
    disk_activity_led();
    return sh_write_blocks(sector, buf, count);
}
