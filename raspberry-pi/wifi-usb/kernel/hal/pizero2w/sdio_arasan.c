/*
 * VibeOS SDIO host transport for the Pi Zero 2W WiFi chip (CYW43439).
 *
 * The Arasan SDHCI controller at 0x3F300000 is muxed to GPIO 34-39 (ALT3)
 * where the WiFi chip's SDIO bus lives. The SD card must run on SDHOST
 * (sdhost.c) for this controller to be free.
 *
 * Register layout: SDHCI spec + BCM2835 ARM Peripherals.
 * CMD52/CMD53 semantics: SDIO Simplified Specification.
 */

#include "../hal.h"
#include "../../printf.h"
#include "../../klog.h"
#include "../../string.h"
#include "sdio_arasan.h"

#define BCM_PERIPH_BASE     0x3F000000
#define SDHCI_BASE          (BCM_PERIPH_BASE + 0x300000)
#define MBOX_BASE           (BCM_PERIPH_BASE + 0xB880)

#define REG_ARG2            0x00
#define REG_BLKSIZECNT      0x04
#define REG_ARG1            0x08
#define REG_CMDTM           0x0C
#define REG_RSP0            0x10
#define REG_DATA            0x20
#define REG_STATUS          0x24
#define REG_CTRL0           0x28
#define REG_CTRL1           0x2C
#define REG_INTR            0x30
#define REG_INTR_MASK       0x34
#define REG_INTR_EN         0x38
#define REG_SLOTISR_VER     0xFC

#define TM_CMD_INDEX(n)     ((n) << 24)
#define TM_RSP_NONE         (0 << 16)
#define TM_RSP_136          (1 << 16)
#define TM_RSP_48           (2 << 16)
#define TM_RSP_48_BUSY      (3 << 16)
#define TM_CRC_EN           (1 << 19)
#define TM_DATA             (1 << 21)
#define TM_DATA_READ        (1 << 4)
#define TM_MULTI_BLK        (1 << 5)
#define TM_BLK_CNT_EN       (1 << 1)

#define INTR_CMD_DONE       (1 << 0)
#define INTR_DATA_DONE      (1 << 1)
#define INTR_WRITE_READY    (1 << 4)
#define INTR_READ_READY     (1 << 5)
#define INTR_ERR            0xFFFF0000

#define CMD_INHIBIT         (1 << 0)
#define DAT_INHIBIT         (1 << 1)
#define RESET_CMD           (1 << 25)
#define RESET_DAT           (1 << 26)
#define R5_ERRORS           0xCB00
#define CCCR_IO_ENABLE      0x02
#define CCCR_IO_READY       0x03
#define CCCR_IO_ABORT       0x06

#define WL_ON_GPIO          41
#define WIFI_CLK_GPIO       43
#define CM_GP2CTL           (BCM_PERIPH_BASE + 0x101080u)
#define CM_GP2DIV           (BCM_PERIPH_BASE + 0x101084u)
#define CM_PASS             0x5a000000u
#define CM_BUSY             (1u << 7)
#define CM_ENAB             (1u << 4)
#define CM_OSC              1u
#define CM_MASH1            (1u << 9)
/* 19.2 MHz / 32768 Hz = 585 + 3840/4096. Pi Zero 2 W only. */
#define WIFI_CLK_DIV        ((585u << 12) | 3840u)
#define GPIO_BASE           (BCM_PERIPH_BASE + 0x200000u)

static inline uint32_t rd(uint32_t reg) {
    return *(volatile uint32_t *)(uintptr_t)(SDHCI_BASE + reg);
}

static uint32_t sd_clk_hz;
static void delay_us(uint32_t us);

static inline void wr(uint32_t reg, uint32_t val) {
    *(volatile uint32_t *)(uintptr_t)(SDHCI_BASE + reg) = val;
    /* Match the Linux workaround for Arasan register writes at init clock. */
    if (sd_clk_hz <= 400000) {
        delay_us(sd_clk_hz ? (4000000 + sd_clk_hz - 1) / sd_clk_hz : 10);
    }
}

static inline void barrier(void) {
    __asm__ volatile("dsb sy" ::: "memory");
}

static void delay_us(uint32_t us) {
    uint32_t start = hal_get_time_us();
    while ((hal_get_time_us() - start) < us) {
        __asm__ volatile("nop");
    }
}

static inline uint32_t mmio(uint32_t addr) {
    return *(volatile uint32_t *)(uintptr_t)addr;
}
static inline void mmio_write(uint32_t addr, uint32_t value) {
    *(volatile uint32_t *)(uintptr_t)addr = value;
    barrier();
}
static int clock_busy(int want) {
    uint32_t start = hal_get_time_us();
    while (!!(mmio(CM_GP2CTL) & CM_BUSY) != want) {
        if ((uint32_t)(hal_get_time_us() - start) >= 100000u) return -1;
        delay_us(5);
    }
    return 0;
}
static int wifi_ref_clock(void) {
    uint32_t old = mmio(CM_GP2CTL);
    printf("[SDIO] GPCLK2 before ctl=%08x div=%08x\n", old, mmio(CM_GP2DIV));
    /* Stop with existing source/MASH, then program divider while not busy. */
    gpio_set_function(WIFI_CLK_GPIO, 0);
    mmio_write(CM_GP2CTL, CM_PASS | (old & 0x70fu));
    if (clock_busy(0) < 0) { printf("[SDIO] GPCLK2 stop timeout\n"); return -1; }
    mmio_write(CM_GP2DIV, CM_PASS | WIFI_CLK_DIV);
    mmio_write(CM_GP2CTL, CM_PASS | CM_MASH1 | CM_OSC);
    mmio_write(CM_GP2CTL, CM_PASS | CM_MASH1 | CM_OSC | CM_ENAB);
    if (clock_busy(1) < 0) { printf("[SDIO] GPCLK2 start timeout\n"); return -1; }
    gpio_set_pull(WIFI_CLK_GPIO, GPIO_PULL_NONE);
    gpio_set_function(WIFI_CLK_GPIO, 4); /* ALT0 = GPCLK2 */
    delay_us(2000);
    printf("[SDIO] GPCLK2 ctl=%08x div=%08x GPIO43 ALT0\n", mmio(CM_GP2CTL), mmio(CM_GP2DIV));
    return 0;
}

static uint32_t clk_base;
static int sdio_ready;

/* --- Mailbox (EMMC clock query) --- */

static uint32_t __attribute__((aligned(64))) sdio_prop[32];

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

static uint32_t query_emmc_clock(void) {
    sdio_prop[0] = 32;
    sdio_prop[1] = 0;
    sdio_prop[2] = 0x00030002;  /* Get Clock Rate */
    sdio_prop[3] = 8;
    sdio_prop[4] = 4;
    sdio_prop[5] = 1;           /* EMMC clock */
    sdio_prop[6] = 0;
    sdio_prop[7] = 0;

    uint32_t addr = ((uint32_t)(uint64_t)sdio_prop) | 0xC0000000;
    cache_clean((void *)sdio_prop, sizeof(sdio_prop));
    barrier();

    uint32_t start = hal_get_time_us();
    while (*(volatile uint32_t *)(MBOX_BASE + 0x38) & 0x80000000) {
        if (hal_get_time_us() - start > 1000000) return 100000000;
    }
    *(volatile uint32_t *)(MBOX_BASE + 0x20) = (addr & ~0xFU) | 8;
    barrier();

    start = hal_get_time_us();
    for (;;) {
        while (*(volatile uint32_t *)(MBOX_BASE + 0x18) & 0x40000000) {
            if (hal_get_time_us() - start > 1000000) return 100000000;
        }
        barrier();
        uint32_t resp = *(volatile uint32_t *)(MBOX_BASE + 0x00);
        if ((resp & 0x3FFFFFFFu) == ((addr|8u) & 0x3FFFFFFFu)) break;
        if (hal_get_time_us() - start > 1000000) return 100000000;
    }
    barrier();
    cache_invalidate((void *)sdio_prop, sizeof(sdio_prop));

    if (sdio_prop[1] != 0x80000000 || sdio_prop[4] != 0x80000008u || sdio_prop[5] != 1 || sdio_prop[6] < 1000000u || sdio_prop[6] > 500000000u) {
        return 100000000;
    }
    return sdio_prop[6];
}

/* --- Clock / command engine (Arasan) --- */

static int wait_idle(uint32_t mask) {
    uint32_t start = hal_get_time_us();
    while (rd(REG_STATUS) & mask) {
        if (hal_get_time_us() - start >= 100000) return -1;
        delay_us(1);
    }
    return 0;
}

static int set_clock(uint32_t target_hz) {
    if (wait_idle(CMD_INHIBIT | DAT_INHIBIT) < 0) return -1;

    uint32_t ctrl1 = rd(REG_CTRL1);
    ctrl1 &= ~(1 << 2);
    wr(REG_CTRL1, ctrl1);
    delay_us(2000);

    uint32_t div = clk_base / target_hz;
    if (clk_base % target_hz) div++;
    uint32_t shift = 0;
    while ((1u << shift) < div && shift < 10) shift++;
    div = (shift == 0) ? 0 : (1 << (shift - 1));
    sd_clk_hz = div ? clk_base / (2 * div) : clk_base;

    ctrl1 &= ~0xFFE0;
    ctrl1 |= ((div & 0xFF) << 8) | (((div >> 8) & 0x3) << 6);
    wr(REG_CTRL1, ctrl1);
    delay_us(2000);

    uint32_t start = hal_get_time_us();
    while (!(rd(REG_CTRL1) & (1u << 1))) {
        if ((uint32_t)(hal_get_time_us() - start) >= 100000u) {
            printf("[SDIO] internal clock not stable ctrl1=%08x\n", rd(REG_CTRL1));
            return -1;
        }
        delay_us(10);
    }
    ctrl1 = rd(REG_CTRL1) | (1u << 2);
    wr(REG_CTRL1, ctrl1);
    delay_us(2000);
    return 0;
}

static uint32_t last_intr;

static void reset_lines(uint32_t mask) {
    wr(REG_CTRL1, rd(REG_CTRL1) | mask);
    uint32_t start = hal_get_time_us();
    while ((rd(REG_CTRL1) & mask) && hal_get_time_us() - start < 10000) {
        delay_us(10);
    }
}

static int sd_cmd(uint32_t cmd_flags, uint32_t arg, uint32_t *resp) {
    uint32_t inhibit = CMD_INHIBIT;
    if (cmd_flags & TM_DATA) inhibit |= DAT_INHIBIT;
    if (wait_idle(inhibit) < 0) {
        last_intr = rd(REG_INTR) | 0x80000000;
        reset_lines(RESET_CMD);
        return -1;
    }

    wr(REG_INTR, INTR_CMD_DONE | INTR_DATA_DONE | INTR_WRITE_READY |
                 INTR_READ_READY | INTR_ERR);
    wr(REG_ARG1, arg);
    wr(REG_CMDTM, cmd_flags);

    uint32_t intr = 0;
    uint32_t start = hal_get_time_us();
    for (;;) {
        intr = rd(REG_INTR);
        if (intr & (INTR_CMD_DONE | INTR_ERR)) break;
        if (hal_get_time_us() - start > 100000) {
            last_intr = intr | 0x80000000;  /* timeout marker */
            wr(REG_INTR, INTR_CMD_DONE | INTR_ERR);
            reset_lines(RESET_CMD);
            return -1;
        }
    }
    last_intr = intr;
    wr(REG_INTR, INTR_CMD_DONE | INTR_ERR);

    if (intr & INTR_ERR) {
        reset_lines(RESET_CMD);
        return -1;
    }

    if (resp) {
        resp[0] = rd(REG_RSP0);
        resp[1] = rd(REG_RSP0 + 4);
        resp[2] = rd(REG_RSP0 + 8);
        resp[3] = rd(REG_RSP0 + 12);
    }
    return 0;
}

/* --- CMD52 --- */

static uint32_t last_r5;

int sdio_arasan_set_clock(uint32_t hz) {
    if (set_clock(hz) < 0) {
        printf("[SDIO] Cannot change clock: controller busy (status=0x%x)\n",
               rd(REG_STATUS));
        return -1;
    }
    printf("[SDIO] Bus clock %u Hz (default speed)\n", sd_clk_hz);
    return 0;
}

int sdio_cmd52_read(uint32_t fn, uint32_t addr) {
    uint32_t resp[4];
    uint32_t arg = (fn << 28) | (addr << 9);
    if (sd_cmd(TM_CMD_INDEX(52) | TM_RSP_48 | TM_CRC_EN, arg, resp) < 0) {
        last_r5 = 0xFFFFFFFF;
        return -1;
    }
    last_r5 = resp[0];
    if (resp[0] & R5_ERRORS) return -1;
    return resp[0] & 0xFF;
}

int sdio_cmd52_write(uint32_t fn, uint32_t addr, uint8_t val) {
    uint32_t resp[4];
    uint32_t arg = (1u << 31) | (fn << 28) | (addr << 9) | val;
    if (sd_cmd(TM_CMD_INDEX(52) | TM_RSP_48 | TM_CRC_EN, arg, resp) < 0) {
        last_r5 = 0xFFFFFFFF;
        return -1;
    }
    last_r5 = resp[0];
    if (resp[0] & R5_ERRORS) return -1;
    return 0;
}

/* --- CMD53 --- */

/* Bounce buffer: Arasan FIFO is word-wide; keep transfers word-aligned */
static uint32_t __attribute__((aligned(8))) bounce[128];  /* 512 bytes */

static int wait_data_irq(uint32_t mask) {
    uint32_t start = hal_get_time_us();
    for (;;) {
        last_intr = rd(REG_INTR);
        if (last_intr & INTR_ERR) return -1;
        if (last_intr & mask) {
            wr(REG_INTR, mask);
            return 0;
        }
        if (hal_get_time_us() - start >= 200000) return -1;
    }
}

static int cmd53_data(uint32_t blocks, uint32_t blksz, int write) {
    uint32_t ready = write ? INTR_WRITE_READY : INTR_READ_READY;
    uint32_t words_per_block = (blksz + 3) / 4;
    uint32_t *word = bounce;
    for (uint32_t block = 0; block < blocks; block++) {
        if (wait_data_irq(ready) < 0) return -1;
        for (uint32_t i = 0; i < words_per_block; i++, word++) {
            if (write) wr(REG_DATA, *word);
            else *word = rd(REG_DATA);
        }
    }
    return wait_data_irq(INTR_DATA_DONE);
}

/* Protect the shared bounce buffer and avoid interrupt latency during PIO. */
static uint64_t sdio_irq_save(void) {
    uint64_t daif;
    __asm__ volatile("mrs %0, daif" : "=r"(daif));
    __asm__ volatile("msr daifset, #2" ::: "memory");
    return daif;
}

static void sdio_irq_restore(uint64_t daif) {
    __asm__ volatile("msr daif, %0" :: "r"(daif) : "memory");
}

static int cmd53_xfer(uint32_t fn, uint32_t addr, void *dst, const void *src,
                      uint32_t len, int block_mode, int increment) {
    uint64_t daif = sdio_irq_save();
    int write = src != NULL;
    uint32_t blocks = block_mode ? len / SDIO_BLOCK_SIZE : 1;
    uint32_t blksz = block_mode ? SDIO_BLOCK_SIZE : len;
    uint32_t count = block_mode ? blocks : len;
    uint32_t arg = (write ? (1u << 31) : 0) | (fn << 28) |
                   (block_mode ? (1 << 27) : 0) | (increment ? (1 << 26) : 0) |
                   (addr << 9) | (count & 0x1FF);

    if (write) {
        bounce[(len - 1) / 4] = 0;
        memcpy(bounce, src, len);
    }
    wr(REG_BLKSIZECNT, (blocks << 16) | blksz);

    uint32_t cmd = TM_CMD_INDEX(53) | TM_RSP_48 | TM_CRC_EN | TM_DATA;
    if (!write) cmd |= TM_DATA_READ;
    if (blocks > 1) cmd |= TM_MULTI_BLK | TM_BLK_CNT_EN;

    uint32_t resp[4] = {0};
    if (sd_cmd(cmd, arg, resp) == 0 && !(resp[0] & R5_ERRORS) &&
        cmd53_data(blocks, blksz, write) == 0) {
        if (!write) memcpy(dst, bounce, len);
        sdio_irq_restore(daif);
        return 0;
    }

    uint32_t intr = last_intr;
    uint32_t status = rd(REG_STATUS);
    if (status & DAT_INHIBIT) sdio_cmd52_write(SDIO_FN_BUS, CCCR_IO_ABORT, fn);
    reset_lines(RESET_DAT);
    sdio_irq_restore(daif);
    printf("[SDIO] CMD53 %s failed: fn%u addr=0x%x len=%u r5=0x%x intr=0x%x stat=0x%x\n",
           write ? "write" : "read", fn, addr, len, resp[0], intr, status);
    return -1;
}

int sdio_cmd53_read(uint32_t fn, uint32_t addr, void *buf, uint32_t len,
                    int block_mode, int increment) {
    if (!sdio_ready || !buf || len == 0 || (block_mode && len % SDIO_BLOCK_SIZE)) return -1;
    uint8_t *p = (uint8_t *)buf;

    while (len) {
        uint32_t n = len > 512 ? 512 : len;
        if (cmd53_xfer(fn, addr, p, NULL, n, block_mode, increment) < 0) {
            return -1;
        }
        p += n;
        len -= n;
        if (increment) addr += n;
    }
    return 0;
}

int sdio_cmd53_write(uint32_t fn, uint32_t addr, const void *buf, uint32_t len,
                     int block_mode, int increment) {
    if (!sdio_ready || !buf || len == 0 || (block_mode && len % SDIO_BLOCK_SIZE)) return -1;
    const uint8_t *p = (const uint8_t *)buf;

    while (len) {
        uint32_t n = len > 512 ? 512 : len;
        if (cmd53_xfer(fn, addr, NULL, p, n, block_mode, increment) < 0) {
            return -1;
        }
        p += n;
        len -= n;
        if (increment) addr += n;
    }
    return 0;
}

/* --- Init --- */

int sdio_arasan_init(void) {
    uint32_t resp[4];

    printf("[SDIO] Initializing Arasan for WiFi (GPIO 34-39)...\n");

    sdio_ready = 0;
    sd_clk_hz = 0;

    /* Hold the radio in reset while we route clock and bus. SDHOST owns
     * the card pins in the original VibeOS; this diagnostic does not use
     * the SD card after boot, so disconnect the competing SDHCI pin mux. */
    gpio_set(WL_ON_GPIO, 0);
    gpio_set_function(WL_ON_GPIO, GPIO_OUTPUT);
    delay_us(20000);
    for (int pin = 48; pin <= 53; ++pin) gpio_set_function(pin, 4); /* SDHOST ALT0 */
    if (wifi_ref_clock() < 0) return -1;
    for (int pin = 34; pin <= 39; ++pin) gpio_set_function(pin, GPIO_ALT3);
    gpio_set_pull(34, GPIO_PULL_NONE);
    gpio_set_pull_mask(0xF8, 1, GPIO_PULL_UP);
    gpio_set(WL_ON_GPIO, 1);
    delay_us(150000);
    printf("[SDIO] FSEL3=%08x FSEL4=%08x FSEL5=%08x\n", mmio(GPIO_BASE+12), mmio(GPIO_BASE+16), mmio(GPIO_BASE+20));
    printf("[SDIO] GPLEV1=%08x (WL_ON bit9)\n", mmio(GPIO_BASE+0x38));
    clk_base = query_emmc_clock();
    printf("[SDIO] EMMC base clock %u Hz\n", clk_base);

    /* Controller reset */
    uint32_t ctrl1 = rd(REG_CTRL1);
    ctrl1 |= (1 << 24);
    ctrl1 &= ~(1 << 2);
    ctrl1 &= ~(1 << 0);
    wr(REG_CTRL1, ctrl1);

    uint32_t start = hal_get_time_us();
    while ((rd(REG_CTRL1) & (7 << 24)) && hal_get_time_us() - start < 100000) {
        delay_us(100);
    }
    if (rd(REG_CTRL1) & (7 << 24)) {
        printf("[SDIO] Controller reset timeout\n");
        return -1;
    }

    uint32_t ver = (rd(REG_SLOTISR_VER) >> 16) & 0xFF;
    if (ver < 2) {
        printf("[SDIO] Unsupported SDHCI version %u\n", ver);
        return -1;
    }

    ctrl1 = rd(REG_CTRL1);
    ctrl1 |= (1 << 0);
    wr(REG_CTRL1, ctrl1);

    if (set_clock(400000) < 0) return -1;

    printf("[SDIO] bus %u Hz ctrl0=%08x ctrl1=%08x\n", sd_clk_hz, rd(REG_CTRL0), rd(REG_CTRL1));

    wr(REG_INTR_EN, 0);
    wr(REG_INTR, 0xFFFFFFFF);
    wr(REG_INTR_MASK, 0xFFFFFFFF);

    ctrl1 = rd(REG_CTRL1);
    ctrl1 = (ctrl1 & ~(0xFu << 16)) | (0xEu << 16);
    wr(REG_CTRL1, ctrl1);

    /* CMD0: reset */
    if (sd_cmd(TM_CMD_INDEX(0) | TM_RSP_NONE, 0, NULL) < 0) {
        printf("[SDIO] CMD0 failed intr=%08x stat=%08x\n", last_intr, rd(REG_STATUS));
        return -1;
    }

    /* Probe R4 with zero OCR; then negotiate only the 3.2-3.4 V window.
     * Bounded retries distinguish no response from card not ready. */
    uint32_t ocr = 0;
    int got = 0;
    for (unsigned i = 0; i < 10; ++i) {
        if (!sd_cmd(TM_CMD_INDEX(5) | TM_RSP_48, 0, resp)) { got = 1; break; }
        printf("[SDIO] CMD5 probe %u intr=%08x stat=%08x\n", i+1, last_intr, rd(REG_STATUS));
        delay_us(20000);
    }
    if (!got) {
        printf("[SDIO] CMD5 no response ctrl1=%08x lev=%08x\n", rd(REG_CTRL1), mmio(GPIO_BASE+0x38));
        return -1;
    }
    printf("[SDIO] CMD5 R4=%08x\n", resp[0]);
    ocr = resp[0] & 0x00300000u;
    if (!ocr) { printf("[SDIO] No compatible 3.3V OCR\n"); return -1; }
    int ready = 0;
    for (unsigned i = 0; i < 100; ++i) {
        if (!sd_cmd(TM_CMD_INDEX(5) | TM_RSP_48, ocr, resp) && (resp[0] & (1u << 31))) { ready = 1; break; }
        delay_us(10000);
    }
    if (!ready) {
        printf("[SDIO] CMD5 ready timeout intr=%08x R4=%08x\n", last_intr, resp[0]);
        return -1;
    }
    uint32_t nfunc = (resp[0] >> 28) & 7;
    printf("[SDIO] CMD5 OK: OCR=0x%x, %u functions\n", resp[0] & 0xFFFFFF, nfunc);
    klog_save("/vibeos.log");
    if (nfunc < 2) {
        printf("[SDIO] Expected at least 2 SDIO functions\n");
        return -1;
    }

    /* CMD3: RCA */
    int c3 = -1;
    for (int i = 0; i < 3 && c3 < 0; i++) {
        c3 = sd_cmd(TM_CMD_INDEX(3) | TM_RSP_48 | TM_CRC_EN, 0, resp);
        if (c3 < 0) {
            printf("[SDIO] CMD3 try %d failed intr=0x%x\n", i, last_intr);
            delay_us(1000);
        }
    }
    if (c3 < 0) {
        printf("[SDIO] CMD3 failed\n");
        return -1;
    }
    uint32_t rca = resp[0] & 0xFFFF0000;
    printf("[SDIO] CMD3 RCA=0x%x\n", rca);

    /* CMD7: select */
    if (sd_cmd(TM_CMD_INDEX(7) | TM_RSP_48_BUSY | TM_CRC_EN, rca, NULL) < 0 ||
        wait_idle(DAT_INHIBIT) < 0) {
        printf("[SDIO] CMD7 select failed: intr=0x%x status=0x%x\n",
               last_intr, rd(REG_STATUS));
        return -1;
    }

    /* Enable F1 (backplane) */
    int up = 0;
    for (int i = 0; i < 100; i++) {
        if (sdio_cmd52_write(SDIO_FN_BUS, CCCR_IO_ENABLE, 0x02) == 0 &&
            sdio_cmd52_read(SDIO_FN_BUS, CCCR_IO_ENABLE) == 0x02) {
            up = 1;
            break;
        }
        delay_us(1000);
    }
    if (!up) {
        printf("[SDIO] F1 enable timeout: r5=0x%x intr=0x%x\n", last_r5, last_intr);
        return -1;
    }

    /* 4-bit bus (card + host) */
    int bictl = sdio_cmd52_read(SDIO_FN_BUS, 0x07);
    if (bictl < 0) return -1;
    if (sdio_cmd52_write(SDIO_FN_BUS, 0x07, (bictl & ~3) | 2) < 0) return -1;
    uint32_t ctrl0 = rd(REG_CTRL0);
    ctrl0 |= (1 << 1);
    wr(REG_CTRL0, ctrl0);

    /* Program each function's two-byte FBR block-size field. */
    for (uint32_t fn = SDIO_FN_BACKPLANE; fn <= SDIO_FN_WLAN; fn++) {
        uint32_t addr = (fn << 8) | 0x10;
        if (sdio_cmd52_write(SDIO_FN_BUS, addr, SDIO_BLOCK_SIZE) < 0 ||
            sdio_cmd52_write(SDIO_FN_BUS, addr + 1, 0) < 0 ||
            sdio_cmd52_read(SDIO_FN_BUS, addr) != SDIO_BLOCK_SIZE ||
            sdio_cmd52_read(SDIO_FN_BUS, addr + 1) != 0) {
            printf("[SDIO] Cannot set F%u block size\n", fn);
            return -1;
        }
    }

    if (sdio_arasan_set_clock(12500000) < 0) return -1;

    /* Wait for F1 ready */
    up = 0;
    for (int i = 0; i < 100; i++) {
        int rdy = sdio_cmd52_read(SDIO_FN_BUS, CCCR_IO_READY);
        if (rdy > 0 && (rdy & 0x02)) {
            up = 1;
            break;
        }
        delay_us(1000);
    }
    if (!up) {
        printf("[SDIO] F1 ready timeout\n");
        return -1;
    }

    sdio_ready = 1;
    printf("[SDIO] Bus ready\n");
    return 0;
}

void sdio_arasan_shutdown(void) {
    sdio_ready = 0;
    gpio_set(WL_ON_GPIO, 0);
}
