/*
 * VibeOS CYW43439 WiFi driver for Raspberry Pi Zero 2W
 *
 * The tested board reports chip ID 43430 (brcmfmac "43436" firmware family).
 * Protocol reference: brcmfmac (Linux) and cyw43-driver (bare metal, MIT).
 *
 * Layers:
 *   - SDIO transport (hal/pizero2w/sdio_arasan.c): CMD52/CMD53
 *   - Backplane access through the F1 32KB window
 *   - Firmware/nvram/CLM download into chip SRAM
 *   - SDPCM framing on F2: control (ioctls), events, data (BDC + Ethernet)
 *   - Fullmac offload: firmware does MLME + WPA2 handshake
 */

#include "cyw43.h"
#include "string.h"

#ifdef TARGET_PI

#include "hal/hal.h"
#include "hal/pizero2w/sdio_arasan.h"
#include "printf.h"
#include "string.h"
#include "memory.h"
#include "fat32.h"
#include "klog.h"
#include "irq.h"
#include "dhcp.h"

extern int sdhost_is_active(void);

/* --- Backplane addresses (4343x family) --- */
#define CHIPCOMMON_BASE     0x18000000
#define SDIO_CORE_BASE      0x18002000
#define WLAN_ARM_BASE       0x18003000
#define SOCSRAM_BASE        0x18004000
#define BP_ADDR_MASK        0x7FFF
#define BP_ACCESS_32        0x8000
#define BP_WINDOW_INVALID   0xFFFFFFFFu
#define WRAPPER_OFFSET      0x100000  /* AI core IOCTL/RESETCTL live in wrapper space */

#define SDIO_INT_STATUS     (SDIO_CORE_BASE + 0x20)
#define SDIO_INT_HOST_MASK  (SDIO_CORE_BASE + 0x24)
#define SDIO_FUNC_INT_MASK  (SDIO_CORE_BASE + 0x34)
#define SDIO_TO_SB_MAILBOX  (SDIO_CORE_BASE + 0x40)
#define SDIO_TO_SB_MAILBOX_DATA (SDIO_CORE_BASE + 0x48)
#define SDPCM_PROTOCOL_VERSION  4

#define AI_IOCTRL           0x408
#define AI_RESETCTRL        0x800
#define SICF_FGC            0x0002
#define SICF_CLOCK_EN       0x0001

/* F1 registers */
#define F1_WATERMARK        0x10008
#define F1_SBADDR_LOW       0x1000A
#define F1_SBADDR_MID       0x1000B
#define F1_SBADDR_HIGH      0x1000C
#define F1_CHIPCLKCSR       0x1000E
#define F1_PULL_UP          0x1000F
#define F1_SLEEP_CSR        0x1001F

#define CLK_FORCE_ALP       0x01
#define CLK_FORCE_HT        0x02
#define CLK_ALP_AVAIL_REQ   0x08
#define CLK_HT_AVAIL_REQ    0x10
#define CLK_HW_CLKREQ_OFF   0x20
#define CLK_ALP_AVAIL       0x40
#define CLK_HT_AVAIL        0x80
#define SLEEP_KEEP_SDIO_ON  0x01

/* CCCR (fn0) registers */
#define CCCR_IOEN           0x02
#define CCCR_IORDY          0x03
#define CCCR_INTEN          0x04
#define IOEN_F1             0x02
#define IOEN_F2             0x04

/* Ioctl numbers */
#define WLC_UP              2
#define WLC_SET_INFRA       20
#define WLC_SET_AUTH        22
#define WLC_SET_SSID        26
#define WLC_DISASSOC        52
#define WLC_SET_ANTDIV      64
#define WLC_SET_PM          86
#define WLC_SET_WSEC        134
#define WLC_SET_WPA_AUTH    165
#define WLC_GET_VAR         262
#define WLC_SET_VAR         263
#define WLC_SET_WSEC_PMK    268
#define WLC_GET_RSSI        255
#define WLC_GET_VERSION     1

/* Event types */
#define EV_SET_SSID         0
#define EV_AUTH             3
#define EV_DEAUTH_IND       6
#define EV_DISASSOC         11
#define EV_DISASSOC_IND     12
#define EV_LINK             16
#define EV_PSK_SUP          46
#define EV_ESCAN_RESULT     69

#define SDPCM_HDR_LEN       12
#define IOCTL_HDR_LEN       16
#define BDC_HDR_LEN         4
#define ETH_HDR_LEN         14
#define BCM_EVENT_HDR_LEN   10
#define BCM_EVENT_MSG_LEN   48
#define ESCAN_RESULT_HDR_LEN 12
#define SDPCM_MAX_FRAME_LEN 2048

#define FW_PATH             "/firmware/brcmfmac43436-sdio.bin"
#define NVRAM_PATH          "/firmware/brcmfmac43436-sdio.txt"
#define CLM_PATH            "/firmware/brcmfmac43436-sdio.clm_blob"

/* --- Little/big endian helpers --- */

static uint16_t get_le16(const uint8_t *p) {
    return p[0] | (p[1] << 8);
}

static uint32_t get_le32(const uint8_t *p) {
    return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = v; p[1] = v >> 8;
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}

static void delay_us(uint32_t us) {
    uint32_t start = hal_get_time_us();
    while ((hal_get_time_us() - start) < us) {
        __asm__ volatile("nop");
    }
}

static int wait_sdio_bit(uint32_t fn, uint32_t reg, uint8_t mask, uint32_t timeout_us) {
    uint32_t start = hal_get_time_us();
    do {
        int value = sdio_cmd52_read(fn, reg);
        if (value >= 0 && (value & mask) == mask) return 0;
        delay_us(1000);
    } while (hal_get_time_us() - start < timeout_us);
    return -1;
}

static uint16_t get_be16(const uint8_t *p) {
    return (p[0] << 8) | p[1];
}

static uint32_t get_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

/* --- Driver state --- */

static int wifi_state = WIFI_STATE_UNAVAILABLE;
static uint8_t wifi_mac[6];
static char cur_ssid[33];

static uint8_t tx_seq;
static uint8_t last_credit;
static uint8_t wlan_fc;
static uint16_t ioctl_id;

static uint8_t tx_buf[SDPCM_MAX_FRAME_LEN] __attribute__((aligned(8)));
static uint8_t rx_buf[SDPCM_MAX_FRAME_LEN + SDIO_BLOCK_SIZE - 1] __attribute__((aligned(8)));

/* Ioctl response staging */
static uint8_t resp_buf[1600];
static uint32_t resp_len;
static uint32_t resp_status;
static int resp_ready;

/* RX frame ring (frames arriving while we wait for ioctls) */
#define RX_RING 8
static uint8_t rx_pool[RX_RING][1600];
static uint16_t rx_lens[RX_RING];
static int rx_head, rx_tail;

/* Join state */
#define JOIN_AUTH   1
#define JOIN_LINK   2
#define JOIN_KEYED  4
static int join_bits;
static int join_fail;   /* 0=none 1=generic 3=no-net 4=bad-auth */

/* Scan state */
static wifi_scan_result_t scan_results[16];
static int scan_count;
static int scan_state;  /* 0=idle 1=scanning 2=done -1=failed */
static uint16_t scan_sync_id;

/* --- Backplane access --- */

static uint32_t cur_window = BP_WINDOW_INVALID;

static int set_window(uint32_t addr) {
    addr &= ~BP_ADDR_MASK;
    uint32_t changed = addr ^ cur_window;
    if (((changed & 0xFF000000) &&
         sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_SBADDR_HIGH, addr >> 24) < 0) ||
        ((changed & 0x00FF0000) &&
         sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_SBADDR_MID, addr >> 16) < 0) ||
        ((changed & 0x0000FF00) &&
         sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_SBADDR_LOW, addr >> 8) < 0)) {
        cur_window = BP_WINDOW_INVALID;
        printf("[WIFI] Backplane window select failed at 0x%x\n", addr);
        return -1;
    }
    cur_window = addr;
    return 0;
}

static uint32_t bp_read32(uint32_t addr) {
    uint8_t b[4];
    if (set_window(addr) < 0 ||
        sdio_cmd53_read(SDIO_FN_BACKPLANE, (addr & BP_ADDR_MASK) | BP_ACCESS_32,
                        b, sizeof(b), 0, 1) < 0) {
        return 0xFFFFFFFF;
    }
    return get_le32(b);
}

static int bp_write32(uint32_t addr, uint32_t val) {
    uint8_t b[4];
    put_le32(b, val);
    if (set_window(addr) < 0) return -1;
    return sdio_cmd53_write(SDIO_FN_BACKPLANE, (addr & BP_ADDR_MASK) | BP_ACCESS_32,
                            b, sizeof(b), 0, 1);
}

static int bp_read8(uint32_t addr) {
    if (set_window(addr) < 0) return -1;
    return sdio_cmd52_read(SDIO_FN_BACKPLANE, addr & BP_ADDR_MASK);
}

static int bp_write8(uint32_t addr, uint8_t val) {
    if (set_window(addr) < 0) return -1;
    return sdio_cmd52_write(SDIO_FN_BACKPLANE, addr & BP_ADDR_MASK, val);
}

/* Use one PIO block per CMD53 and split at the 32 KiB window boundary. */
static uint32_t bp_ram_chunk(uint32_t addr, uint32_t len) {
    uint32_t remaining = BP_ADDR_MASK + 1 - (addr & BP_ADDR_MASK);
    if (len > SDIO_BLOCK_SIZE) len = SDIO_BLOCK_SIZE;
    return len < remaining ? len : remaining;
}

static int bp_write_mem(uint32_t addr, const uint8_t *buf, uint32_t len) {
    while (len) {
        uint32_t n = bp_ram_chunk(addr, len);
        uint32_t off = (addr & BP_ADDR_MASK) | BP_ACCESS_32;
        if (set_window(addr) < 0 ||
            sdio_cmd53_write(SDIO_FN_BACKPLANE, off, buf, n, 0, 1) < 0) {
            printf("[WIFI] bp_write fail at 0x%x n=%u\n", addr, n);
            return -1;
        }
        buf += n;
        addr += n;
        len -= n;
    }
    return 0;
}

static int bp_verify_mem(uint32_t addr, const uint8_t *buf, uint32_t len) {
    uint8_t chunk[SDIO_BLOCK_SIZE];
    while (len) {
        uint32_t n = bp_ram_chunk(addr, len);
        uint32_t off = (addr & BP_ADDR_MASK) | BP_ACCESS_32;
        if (set_window(addr) < 0 ||
            sdio_cmd53_read(SDIO_FN_BACKPLANE, off, chunk, n, 0, 1) < 0) {
            printf("[WIFI] bp_read fail at 0x%x n=%u\n", addr, n);
            return -1;
        }
        for (uint32_t i = 0; i < n; i++) {
            if (chunk[i] != buf[i]) {
                printf("[WIFI] RAM verify mismatch at 0x%x: read=0x%x expected=0x%x\n",
                       addr + i, chunk[i], buf[i]);
                return -1;
            }
        }
        buf += n;
        addr += n;
        len -= n;
    }
    return 0;
}

/* --- Core reset --- */

static int core_set_reset(uint32_t wrapbase, int reset) {
    uint32_t control = wrapbase + AI_IOCTRL;
    uint32_t state = wrapbase + AI_RESETCTRL;
    if (bp_write8(control, SICF_FGC | SICF_CLOCK_EN) < 0 ||
        bp_read8(control) < 0 || bp_write8(state, reset) < 0) return -1;

    for (int i = 0; i < 50; i++) {
        int value = bp_read8(state);
        if (value >= 0 && (value & 1) == reset) {
            if (reset) return 0;
            return bp_write8(control, SICF_CLOCK_EN);
        }
        delay_us(50);
    }
    return -1;
}

static uint32_t socram_size(void) {
    uint32_t ci = bp_read32(SOCSRAM_BASE);
    if (ci == 0xFFFFFFFF) return 0;
    uint32_t nb = (ci & 0xF0) >> 4;
    uint32_t total = 0;

    for (uint32_t i = 0; i < nb; i++) {
        if (bp_write32(SOCSRAM_BASE + 0x10, i) < 0) return 0;
        uint32_t bi = bp_read32(SOCSRAM_BASE + 0x40);
        if (bi == 0xFFFFFFFF) return 0;
        total += ((bi & 0x7F) + 1) * ((bi & 0x200) ? 1024 : 8192);
    }
    if (total < 256 * 1024 || total > 1024 * 1024) {
        total = nb * (1u << ((ci & 0xF) + 14));
    }
    if (total < 256 * 1024 || total > 1024 * 1024) {
        total = 512 * 1024;
    }
    return total;
}

/* --- SDPCM --- */

static void rx_enqueue(const uint8_t *frame, uint32_t len) {
    if (len > 1600) return;
    int next = (rx_head + 1) % RX_RING;
    if (next == rx_tail) return;  /* ring full, drop */
    memcpy(rx_pool[rx_head], frame, len);
    rx_lens[rx_head] = len;
    rx_head = next;
}

static void handle_event(const uint8_t *e, uint32_t avail) {
    if (avail < BCM_EVENT_MSG_LEN) return;
    uint16_t flags = get_be16(e + 2);
    uint32_t type = get_be32(e + 4);
    uint32_t status = get_be32(e + 8);
    uint32_t reason = get_be32(e + 12);
    uint32_t dlen = get_be32(e + 20);
    if (dlen > avail - BCM_EVENT_MSG_LEN) return;
    const uint8_t *d = e + BCM_EVENT_MSG_LEN;

    switch (type) {
        case EV_SET_SSID:
            if (status == 3 && reason == 0) join_fail = 3;       /* no such network */
            else if (status != 0) join_fail = 1;
            break;
        case EV_AUTH:
            if (status == 0) join_bits |= JOIN_AUTH;
            else if (status != 2 && status != 5 && status != 6) join_fail = 4;
            break;
        case EV_DEAUTH_IND:
            if (status == 0 && reason == 2) join_fail = 4;       /* wrong password */
            if (wifi_state == WIFI_STATE_CONNECTED) wifi_state = WIFI_STATE_IDLE;
            break;
        case EV_DISASSOC:
        case EV_DISASSOC_IND:
            join_bits &= ~JOIN_LINK;
            if (wifi_state == WIFI_STATE_CONNECTED) {
                printf("[WIFI] Link down (disassoc)\n");
                wifi_state = WIFI_STATE_IDLE;
            }
            break;
        case EV_LINK:
            if (status == 0) {
                if (flags & 1) {
                    join_bits |= JOIN_LINK;
                } else {
                    join_bits &= ~JOIN_LINK;
                    if (wifi_state == WIFI_STATE_CONNECTED) {
                        printf("[WIFI] Link down\n");
                        wifi_state = WIFI_STATE_IDLE;
                    }
                }
            }
            break;
        case EV_PSK_SUP:
            if (status == 6) join_bits |= JOIN_KEYED;            /* WLC_SUP_KEYED */
            else if ((status == 4 || status == 8 || status == 10) && reason == 15) {
                /* key exchange timeout, firmware retries */
            } else join_fail = 4;
            break;
        case EV_ESCAN_RESULT:
            if (scan_state == 1) {
                if (dlen >= ESCAN_RESULT_HDR_LEN && get_le16(d + 8) != scan_sync_id) break;
                if (status == 8) {
                    /* partial: one BSS */
                    if (dlen < ESCAN_RESULT_HDR_LEN + 126 || scan_count >= 16) break;
                    const uint8_t *b = d + ESCAN_RESULT_HDR_LEN;
                    uint32_t bss_len = get_le32(b + 4);
                    uint8_t ssid_len = b[18];
                    if (ssid_len > 32 || bss_len < 126 ||
                        bss_len > dlen - ESCAN_RESULT_HDR_LEN) break;
                    for (int i = 0; i < scan_count; i++) {
                        if (memcmp(scan_results[i].bssid, b + 8, 6) == 0) {
                            return;  /* duplicate */
                        }
                    }
                    wifi_scan_result_t *r = &scan_results[scan_count++];
                    memset(r, 0, sizeof(*r));
                    memcpy(r->ssid, b + 19, ssid_len);
                    memcpy(r->bssid, b + 8, 6);
                    r->rssi = (int8_t)get_le16(b + 78);
                    r->channel = get_le16(b + 72) & 0xFF;
                    r->auth = (get_le16(b + 16) & 0x0010) ? 1 : 0;
                    uint32_t ie_off = get_le16(b + 116);
                    uint32_t ie_len = get_le32(b + 120);
                    if (ie_off >= 126 && ie_off <= bss_len && ie_len <= bss_len - ie_off) {
                        const uint8_t *ie = b + ie_off;
                        const uint8_t *end = ie + ie_len;
                        while (end - ie >= 2) {
                            uint8_t it = ie[0], il = ie[1];
                            if (end - ie < 2 + il) break;
                            if (it == 48) {
                                r->auth = 3;  /* RSN = WPA2 */
                            } else if (it == 221 && il >= 4 &&
                                       ie[2] == 0x00 && ie[3] == 0x50 &&
                                       ie[4] == 0xF2 && ie[5] == 0x01) {
                                if (r->auth < 2) r->auth = 2;  /* WPA */
                            }
                            ie += 2 + il;
                        }
                    }
                } else {
                    scan_state = status == 0 ? 2 : -1;
                    if (scan_state < 0) printf("[WIFI] escan ended with status %u\n", status);
                }
            }
            break;
        default:
            break;
    }
}

/*
 * Read one SDPCM packet from F2.
 * Returns: -1 no packet, -4 flow-control only, 0 ioctl response,
 *          1 event, 2 data frame, other negatives = ignored errors.
 */
static int poll_one(void) {
    if (sdio_cmd53_read(SDIO_FN_WLAN, 0, rx_buf, 4, 0, 0) < 0) {
        return -1;
    }
    uint32_t len = get_le16(rx_buf);
    uint32_t nlen = get_le16(rx_buf + 2);
    if (len == 0 && nlen == 0) return -1;
    if ((len ^ nlen) != 0xFFFF || len < SDPCM_HDR_LEN || len > SDPCM_MAX_FRAME_LEN) {
        return -2;
    }

    uint32_t rest = len - 4;
    uint32_t align = rest <= 8 ? 8 : rest <= 16 ? 16 : (rest + 63) & ~63u;
    int r;
    if (align <= 16) {
        r = sdio_cmd53_read(SDIO_FN_WLAN, 0, rx_buf + 4, align, 0, 0);
    } else {
        r = sdio_cmd53_read(SDIO_FN_WLAN, 0, rx_buf + 4, align, 1, 0);
    }
    if (r < 0) return -1;

    /* Flow control / credits */
    wlan_fc = rx_buf[8];
    uint8_t ch = rx_buf[5] & 0x0F;
    if (ch < 3) {
        uint8_t credit = rx_buf[9] - last_credit;
        if (credit <= 20) last_credit = rx_buf[9];
    }
    if (len == SDPCM_HDR_LEN) return -4;

    uint32_t hdr_len = rx_buf[7];
    if (hdr_len < SDPCM_HDR_LEN || hdr_len > len) return -3;

    if (ch == 0) {
        /* ioctl response */
        if (len < hdr_len + IOCTL_HDR_LEN) return -5;
        uint32_t flags = get_le32(rx_buf + hdr_len + 8);
        uint16_t id = flags >> 16;
        if (id != ioctl_id) return -6;
        resp_status = get_le32(rx_buf + hdr_len + 12);
        resp_len = len - hdr_len - IOCTL_HDR_LEN;
        if (resp_len > sizeof(resp_buf)) resp_len = sizeof(resp_buf);
        memcpy(resp_buf, rx_buf + hdr_len + IOCTL_HDR_LEN, resp_len);
        resp_ready = 1;
        return 0;
    }

    if (ch == 1 || ch == 2) {
        if (len - hdr_len < BDC_HDR_LEN) return -3;
        const uint8_t *bdc = rx_buf + hdr_len;
        uint32_t payload_offset = hdr_len + BDC_HDR_LEN + (bdc[3] << 2);
        if (payload_offset > len) return -3;
        const uint8_t *payload = rx_buf + payload_offset;
        uint32_t plen = len - payload_offset;
        if (ch == 2) {
            rx_enqueue(payload, plen);
            return 2;
        }
        /* Ethernet type 0x886c, followed by a Broadcom header and event. */
        uint32_t event_offset = ETH_HDR_LEN + BCM_EVENT_HDR_LEN;
        if (plen < event_offset + BCM_EVENT_MSG_LEN || get_be16(payload + 12) != 0x886c) return -8;
        handle_event(payload + event_offset, plen - event_offset);
        return 1;
    }

    return -9;
}

static void cyw43_poll(void) {
    for (int i = 0; i < 64; i++) {
        if (poll_one() == -1) break;
    }
}

/* A forced HT clock lets the driver use F2 directly while the chip is awake. */
static int cyw43_wake(void) {
    int clock = sdio_cmd52_read(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR);
    if (clock >= 0 && (clock & CLK_HT_AVAIL)) return 0;

    if (sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_SLEEP_CSR, SLEEP_KEEP_SDIO_ON) < 0 ||
        sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR,
                         CLK_HT_AVAIL_REQ | CLK_FORCE_HT) < 0) return -1;

    int rc = wait_sdio_bit(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR, CLK_HT_AVAIL, 100000);
    if (rc < 0) printf("[WIFI] wake timeout\n");
    return rc;
}

static int sdpcm_send(uint32_t channel, uint32_t len) {
    uint32_t size = SDPCM_HDR_LEN + len;
    if (size > sizeof(tx_buf)) return -1;
    if (cyw43_wake() < 0) return -1;

    /* Wait for TX credits (poll the bus while stalled) */
    uint32_t start = hal_get_time_us();
    uint32_t last_poke = start - 100000;
    while (wlan_fc || last_credit == tx_seq) {
        uint32_t now = hal_get_time_us();
        if (now - last_poke >= 100000) {
            last_poke = now;
            bp_write32(SDIO_TO_SB_MAILBOX, 1 << 3);
        }
        poll_one();
        if (now - start > 1000000) {
            printf("[WIFI] TX credit timeout\n");
            return -1;
        }
    }

    put_le16(tx_buf, size);
    put_le16(tx_buf + 2, ~size);
    tx_buf[4] = tx_seq;
    tx_buf[5] = channel;
    tx_buf[6] = 0;
    tx_buf[7] = SDPCM_HDR_LEN + (channel == 2 ? 2 : 0);
    tx_buf[8] = 0;
    tx_buf[9] = 0;
    tx_buf[10] = 0;
    tx_buf[11] = 0;
    uint32_t padded = (size + 63) & ~63u;
    memset(tx_buf + size, 0, padded - size);
    if (sdio_cmd53_write(SDIO_FN_WLAN, 0, tx_buf, padded, 1, 0) < 0) return -1;
    tx_seq++;
    return 0;
}

/*
 * Send an ioctl and wait for the matching response.
 * buf/len: payload (copied in unless inplace). Response copied back to buf.
 */
static int wl_ioctl(uint32_t cmd, int set, void *buf, uint32_t len, int inplace) {
    if (SDPCM_HDR_LEN + IOCTL_HDR_LEN + len > sizeof(tx_buf)) return -1;

    ioctl_id++;
    put_le32(tx_buf + 12, cmd);
    put_le32(tx_buf + 16, len);
    put_le32(tx_buf + 20, ((uint32_t)ioctl_id << 16) | (set ? 2 : 0));
    put_le32(tx_buf + 24, 0);
    if (!inplace && buf && len) {
        memcpy(tx_buf + 28, buf, len);
    }

    resp_ready = 0;
    if (sdpcm_send(0, IOCTL_HDR_LEN + len) < 0) return -1;

    uint32_t start = hal_get_time_us();
    while (!resp_ready) {
        if (hal_get_time_us() - start > 3000000) {
            printf("[WIFI] ioctl %u timeout\n", cmd);
            return -1;
        }
        poll_one();
        delay_us(200);
    }

    if (buf && len) {
        memcpy(buf, resp_buf, len < resp_len ? len : resp_len);
    }
    if (resp_status != 0) {
        printf("[WIFI] ioctl %u failed status=%d\n", cmd, resp_status);
    }
    return resp_status == 0 ? 0 : -1;
}

/* --- iovar helpers (payload built in place at tx_buf+28) --- */

static int iovar_set_u32(const char *name, uint32_t val) {
    uint32_t nl = strlen(name) + 1;
    memcpy(tx_buf + 28, name, nl);
    put_le32(tx_buf + 28 + nl, val);
    return wl_ioctl(WLC_SET_VAR, 1, NULL, nl + 4, 1);
}

static int iovar_set_u32_u32(const char *name, uint32_t a, uint32_t b) {
    uint32_t nl = strlen(name) + 1;
    memcpy(tx_buf + 28, name, nl);
    put_le32(tx_buf + 28 + nl, a);
    put_le32(tx_buf + 28 + nl + 4, b);
    return wl_ioctl(WLC_SET_VAR, 1, NULL, nl + 8, 1);
}

static int iovar_set_n(const char *name, const void *data, uint32_t len) {
    uint32_t nl = strlen(name) + 1;
    memcpy(tx_buf + 28, name, nl);
    memcpy(tx_buf + 28 + nl, data, len);
    return wl_ioctl(WLC_SET_VAR, 1, NULL, nl + len, 1);
}

static int iovar_get(const char *name, void *out, uint32_t outlen) {
    uint32_t nl = strlen(name) + 1;
    memcpy(tx_buf + 28, name, nl);
    memset(tx_buf + 28 + nl, 0, outlen);
    int r = wl_ioctl(WLC_GET_VAR, 0, tx_buf + 28, nl + outlen, 1);
    if (r == 0 && out) {
        /* GET_VAR response payload is the value alone (no name prefix) */
        memcpy(out, tx_buf + 28, outlen);
    }
    return r;
}

static int ioctl_set_u32(uint32_t cmd, uint32_t val) {
    uint8_t b[4];
    put_le32(b, val);
    return wl_ioctl(cmd, 1, b, 4, 0);
}

/* --- NVRAM --- */

/* Convert key=value lines to a double-NUL-terminated table and append its token. */
static uint8_t *nvram_build(const char *txt, uint32_t txt_len, uint32_t *out_len) {
    uint8_t *buf = malloc(txt_len + 9);
    if (!buf) return NULL;
    uint32_t pos = 0;
    uint32_t i = 0;

    while (i < txt_len) {
        /* line start */
        while (i < txt_len && (txt[i] == ' ' || txt[i] == '\t')) i++;
        uint32_t start = i;
        while (i < txt_len && txt[i] != '\n' && txt[i] != '\r') i++;
        uint32_t end = i;
        while (i < txt_len && (txt[i] == '\n' || txt[i] == '\r')) i++;
        /* trim trailing whitespace */
        while (end > start && (txt[end - 1] == ' ' || txt[end - 1] == '\t')) end--;
        if (end == start || txt[start] == '#' || txt[start] == ';') continue;
        uint32_t n = end - start;
        memcpy(buf + pos, txt + start, n);
        pos += n;
        buf[pos++] = 0;
    }

    if (pos == 0) {
        free(buf);
        return NULL;
    }
    uint32_t padded = (pos + 1 + 3) & ~3u;
    memset(buf + pos, 0, padded - pos);
    uint32_t words = padded / 4;
    put_le32(buf + padded, ((~words & 0xFFFF) << 16) | words);
    *out_len = padded + 4;
    return buf;
}

/* --- CLM --- */

static int clm_load(const uint8_t *clm, uint32_t clm_len) {
    const uint32_t chunk = 1536;
    for (uint32_t off = 0; off < clm_len; off += chunk) {
        uint32_t n = clm_len - off;
        if (n > chunk) n = chunk;
        uint16_t flag = 1 << 12;
        if (off == 0) flag |= 2;
        if (off + n >= clm_len) flag |= 4;

        uint8_t *p = tx_buf + 28;
        memcpy(p, "clmload", 8);
        put_le16(p + 8, flag);
        put_le16(p + 10, 2);
        put_le32(p + 12, n);
        put_le32(p + 16, 0);
        memcpy(p + 20, clm + off, n);
        uint32_t len = (20 + n + 7) & ~7u;
        memset(p + 20 + n, 0, len - 20 - n);
        if (wl_ioctl(WLC_SET_VAR, 1, NULL, len, 1) < 0) {
            printf("[WIFI] CLM chunk failed\n");
            return -1;
        }
    }
    uint32_t status = 1;
    if (iovar_get("clmload_status", &status, 4) < 0 || status != 0) {
        printf("[WIFI] CLM load failed (status %u)\n", status);
        return -1;
    }
    return 0;
}

/* --- Firmware download + chip bringup --- */

static int upload_image(const uint8_t *fw, uint32_t fw_len, const uint8_t *nvram,
                        uint32_t nvram_addr, uint32_t nvram_len) {
    if (bp_write_mem(0, fw, fw_len) < 0 || bp_verify_mem(0, fw, fw_len) < 0) {
        printf("[WIFI] Firmware upload failed\n");
        return -1;
    }
    if (bp_write_mem(nvram_addr, nvram, nvram_len) < 0 ||
        bp_verify_mem(nvram_addr, nvram, nvram_len) < 0) {
        printf("[WIFI] NVRAM upload failed\n");
        return -1;
    }
    return 0;
}

/* Transport and identification only: no firmware upload or radio enable. */
int cyw43_probe_chip(void) {
    cur_window = BP_WINDOW_INVALID;
    if (sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR,
                         CLK_HW_CLKREQ_OFF | CLK_ALP_AVAIL_REQ) < 0 ||
        wait_sdio_bit(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR, CLK_ALP_AVAIL, 100000) < 0 ||
        sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR,
                         CLK_HW_CLKREQ_OFF | CLK_FORCE_ALP) < 0) {
        printf("[WIFI] ALP clock setup failed\n");
        return -1;
    }
    delay_us(65);
    uint32_t chipid = bp_read32(CHIPCOMMON_BASE);
    unsigned id = chipid & 0xFFFF, rev = (chipid >> 16) & 0xF;
    printf("[WIFI] Chip ID: %u (0x%x), rev %u, raw 0x%08x\n", id, id, rev, chipid);
    if (id != 43430 && id != 43439) {
        printf("[WIFI] Chip ID read failed or unsupported chip\n");
        return -1;
    }
    if (id == 43430 && rev == 1) printf("[WIFI] Firmware family: 43436s (BCM43430/1)\n");
    else if (id == 43430 && rev == 2) printf("[WIFI] Firmware family: 43436 (BCM43430/2)\n");
    else printf("[WIFI] Firmware family needs verification\n");
    return 0;
}

static int chip_bringup(const uint8_t *fw, uint32_t fw_len,
                        const uint8_t *nvram, uint32_t nvram_len) {
    if (cyw43_probe_chip() < 0) return -1;
    uint32_t actual_chip = bp_read32(CHIPCOMMON_BASE);
    if ((actual_chip & 0xffffu) != 43430 || ((actual_chip >> 16) & 15u) != 2u) { printf("[WIFI] Refusing 43436 firmware on other chip revision\n"); return -1; }

    /* Hold ARM in reset, reset SOCRAM */
    if (core_set_reset(WLAN_ARM_BASE + WRAPPER_OFFSET, 1) < 0 ||
        core_set_reset(SOCSRAM_BASE + WRAPPER_OFFSET, 1) < 0 ||
        core_set_reset(SOCSRAM_BASE + WRAPPER_OFFSET, 0) < 0 ||
        /* 4343x: disable SRAM bank 3 remap. */
        bp_write32(SOCSRAM_BASE + 0x10, 3) < 0 ||
        bp_write32(SOCSRAM_BASE + 0x44, 0) < 0) {
        printf("[WIFI] Core reset or SRAM remap failed\n");
        return -1;
    }

    uint32_t ram_size = socram_size();
    if (!ram_size) {
        printf("[WIFI] Cannot read chip RAM size\n");
        return -1;
    }
    uint32_t fw_padded = (fw_len + 3) & ~3u;
    printf("[WIFI] Chip RAM: %u KiB\n", ram_size / 1024);
    if (fw_padded + nvram_len > ram_size) {
        printf("[WIFI] Firmware too large for RAM\n");
        return -1;
    }

    uint32_t nvram_addr = ram_size - nvram_len;
    if (upload_image(fw, fw_padded, nvram, nvram_addr, nvram_len) < 0) {
        printf("[WIFI] RAM upload failed, retrying with a 6.25 MHz SDIO limit\n");
        cur_window = BP_WINDOW_INVALID;
        if (sdio_arasan_set_clock(6250000) < 0 ||
            upload_image(fw, fw_padded, nvram, nvram_addr, nvram_len) < 0) return -1;
    }
    printf("[WIFI] Firmware and NVRAM verified in chip RAM\n");

    if (bp_write32(SDIO_INT_STATUS, 0xFFFFFFFFu) < 0 ||
        core_set_reset(WLAN_ARM_BASE + WRAPPER_OFFSET, 0) < 0) {
        printf("[WIFI] ARM release failed\n");
        return -1;
    }

    if (sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR, CLK_HT_AVAIL_REQ) < 0 ||
        wait_sdio_bit(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR, CLK_HT_AVAIL, 1000000) < 0) {
        printf("[WIFI] HT clock unavailable after ARM release, clkcsr=0x%x\n",
               sdio_cmd52_read(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR));
        return -1;
    }

    /* Advertise the host protocol and enable F2 with HT forced on. */
    if (sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR,
                         CLK_HT_AVAIL_REQ | CLK_FORCE_HT) < 0 ||
        bp_write32(SDIO_TO_SB_MAILBOX_DATA, SDPCM_PROTOCOL_VERSION << 16) < 0 ||
        sdio_cmd52_write(SDIO_FN_BUS, CCCR_IOEN, IOEN_F1 | IOEN_F2) < 0) {
        printf("[WIFI] F2 enable failed\n");
        return -1;
    }

    if (wait_sdio_bit(SDIO_FN_BUS, CCCR_IORDY, IOEN_F2, 3000000) < 0) {
        int ioen = sdio_cmd52_read(SDIO_FN_BUS, CCCR_IOEN);
        int iordy = sdio_cmd52_read(SDIO_FN_BUS, CCCR_IORDY);
        int clkcsr = sdio_cmd52_read(SDIO_FN_BACKPLANE, F1_CHIPCLKCSR);
        printf("[WIFI] F2 ready timeout: ioen=0x%x iordy=0x%x clkcsr=0x%x\n",
               ioen, iordy, clkcsr);
        return -1;
    }

    if (bp_write32(SDIO_INT_HOST_MASK, 0xF0) < 0 ||
        bp_write8(SDIO_FUNC_INT_MASK, 0x03) < 0 ||
        sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_WATERMARK, 8) < 0 ||
        sdio_cmd52_write(SDIO_FN_BUS, CCCR_INTEN, 0x05) < 0) {
        printf("[WIFI] F2 register setup failed\n");
        return -1;
    }

    sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_SLEEP_CSR, SLEEP_KEEP_SDIO_ON);
    sdio_cmd52_write(SDIO_FN_BACKPLANE, F1_PULL_UP, 0);
    printf("[WIFI] F2 ready\n");
    return 0;
}

static int wifi_on(void) {
    /* Country: ISO3166 code with rev 0 (brcmfmac fallback); rev -1 is BADARG */
    static const char ccodes[1][3] = { "RO" };
    uint8_t *p = tx_buf + 28;
    int cok = -1;
    for (int i = 0; i < 1 && cok < 0; i++) {
        memcpy(p, "country", 8);
        memset(p + 8, 0, 12);
        p[8] = ccodes[i][0]; p[9] = ccodes[i][1];
        put_le32(p + 12, 0);
        p[16] = ccodes[i][0]; p[17] = ccodes[i][1];
        cok = wl_ioctl(WLC_SET_VAR, 1, NULL, 20, 1);
    }
    if (cok < 0) { printf("[WIFI] RO regulatory setup failed; radio not enabled\n"); return -1; }
    sleep_ms(50);

    ioctl_set_u32(WLC_SET_ANTDIV, 0);
    iovar_set_u32("bus:txglom", 0);
    iovar_set_u32("apsta", 1);
    iovar_set_u32("ampdu_ba_wsize", 8);
    iovar_set_u32("ampdu_mpdu", 4);
    iovar_set_u32("ampdu_rx_factor", 0);

    /* Enable async events (all except txfail/radio/probe/ifchange/proberesp) */
    p = tx_buf + 28;
    memcpy(p, "bsscfg:event_msgs", 18);
    put_le32(p + 18, 0);
    memset(p + 22, 0xFF, 19);
    int clear[] = {20, 40, 44, 54, 71};
    for (unsigned i = 0; i < sizeof(clear) / sizeof(clear[0]); i++) {
        p[22 + clear[i] / 8] &= ~(1 << (clear[i] % 8));
    }
    wl_ioctl(WLC_SET_VAR, 1, NULL, 18 + 4 + 19, 1);
    sleep_ms(50);

    if (wl_ioctl(WLC_UP, 1, NULL, 0, 0) < 0) {
        printf("[WIFI] WLC_UP failed\n");
        return -1;
    }
    sleep_ms(50);
    return 0;
}

int cyw43_init(void) {
    printf("[WIFI] CYW43439 driver init\n");

    if (!sdhost_is_active()) {
        printf("[WIFI] SD card owns the Arasan controller - WiFi unavailable\n");
        return -1;
    }

    /* Load firmware blobs from the FAT32 root */
    int fw_size = fat32_file_size(FW_PATH);
    int nv_size = fat32_file_size(NVRAM_PATH);
    if (fw_size <= 0 || fw_size > 600 * 1024 || nv_size <= 0 || nv_size > 16 * 1024) {
        printf("[WIFI] Firmware files missing on SD (need %s + .txt)\n", FW_PATH);
        return -1;
    }

    uint8_t *fw = malloc(fw_size + 3);
    char *nv_txt = malloc(nv_size + 1);
    if (!fw || !nv_txt) {
        free(fw); free(nv_txt);
        return -1;
    }
    int fw_read = fat32_read_file(FW_PATH, fw, fw_size);
    int nv_read = fat32_read_file(NVRAM_PATH, nv_txt, nv_size);
    if (fw_read != fw_size || nv_read != nv_size) {
        printf("[WIFI] Firmware read failed (fw %d/%d, nvram %d/%d)\n",
               fw_read, fw_size, nv_read, nv_size);
        free(fw); free(nv_txt);
        return -1;
    }
    memset(fw + fw_size, 0, 3);

    uint32_t nv_len = 0;
    uint8_t *nvram = nvram_build(nv_txt, nv_size, &nv_len);
    free(nv_txt);
    if (!nvram) {
        free(fw);
        return -1;
    }

    int clm_size = fat32_file_size(CLM_PATH);
    uint8_t *clm = NULL;
    if (clm_size > 0 && clm_size < 64 * 1024) {
        clm = malloc(clm_size);
        if (clm && fat32_read_file(CLM_PATH, clm, clm_size) != clm_size) {
            free(clm);
            clm = NULL;
        }
    }

    klog_save("/vibeos.log");
    if (sdio_arasan_init() < 0) {
        sdio_arasan_shutdown();
        free(fw); free(nvram); free(clm);
        return -1;
    }
    klog_save("/vibeos.log");

    cur_window = BP_WINDOW_INVALID;
    if (chip_bringup(fw, fw_size, nvram, nv_len) < 0) {
        free(fw); free(nvram); free(clm);
        sdio_arasan_shutdown();
        return -1;
    }
    klog_save("/vibeos.log");
    free(fw);
    free(nvram);

    /* First control transfer: firmware version */
    char ver[128];
    memset(ver, 0, sizeof(ver));
    if (iovar_get("ver", ver, sizeof(ver) - 1) == 0 && ver[0]) {
        printf("[WIFI] Firmware: %s\n", ver);
    } else {
        printf("[WIFI] No response from firmware\n");
        free(clm);
        sdio_arasan_shutdown();
        return -1;
    }

    if (!clm || clm_load(clm, clm_size) < 0) {
        printf("[WIFI] Regulatory blob required; stopping\n");
        free(clm);
        sdio_arasan_shutdown();
        return -1;
    }
    free(clm);

    if (wifi_on() < 0) {
        sdio_arasan_shutdown();
        return -1;
    }

    /* MAC address from nvram/OTP */
    if (iovar_get("cur_etheraddr", wifi_mac, 6) < 0) {
        memset(wifi_mac, 0, 6);
    }
    int zero = 1, ff = 1;
    for (int i = 0; i < 6; i++) {
        if (wifi_mac[i] != 0) zero = 0;
        if (wifi_mac[i] != 0xFF) ff = 0;
    }
    if (zero || ff) {
        /* locally administered fallback */
        wifi_mac[0] = 0x02; wifi_mac[1] = 0x42; wifi_mac[2] = 0x56;
        wifi_mac[3] = 0x4F; wifi_mac[4] = 0x53; wifi_mac[5] = 0x01;
    }
    printf("[WIFI] MAC %x:%x:%x:%x:%x:%x\n",
           wifi_mac[0], wifi_mac[1], wifi_mac[2],
           wifi_mac[3], wifi_mac[4], wifi_mac[5]);

    wifi_state = WIFI_STATE_IDLE;
    printf("[WIFI] Ready\n");
    return 0;
}

/* --- Data path (net_driver_t) --- */

static void cyw_get_mac(uint8_t *mac) {
    memcpy(mac, wifi_mac, 6);
}

static int cyw_send(const void *data, uint32_t len) {
    if (wifi_state != WIFI_STATE_CONNECTED || len > 1514) return -1;
    tx_buf[12] = 0;
    tx_buf[13] = 0;
    tx_buf[14] = 0x20;  /* BDC version 2 */
    tx_buf[15] = 0;     /* priority */
    tx_buf[16] = 0;     /* interface 0 (STA) */
    tx_buf[17] = 0;     /* data offset */
    memcpy(tx_buf + 18, data, len);
    return sdpcm_send(2, 6 + len);
}

static int cyw_has_packet(void) {
    if (wifi_state == WIFI_STATE_UNAVAILABLE) return 0;
    if (rx_head == rx_tail) {
        poll_one();
    }
    return rx_head != rx_tail;
}

static int cyw_recv(void *buf, uint32_t maxlen) {
    if (rx_head == rx_tail) return 0;
    uint32_t len = rx_lens[rx_tail];
    if (len > maxlen) len = maxlen;
    memcpy(buf, rx_pool[rx_tail], len);
    rx_tail = (rx_tail + 1) % RX_RING;
    return len;
}

const net_driver_t cyw43_net_driver = {
    .get_mac = cyw_get_mac,
    .send = cyw_send,
    .recv = cyw_recv,
    .has_packet = cyw_has_packet,
};

/* --- Control API --- */

int cyw43_link_state(void){return wifi_state;}
void cyw43_cached_ssid(char s[33]){memcpy(s,cur_ssid,33);s[32]=0;}
int cyw43_available(void) {
    return wifi_state != WIFI_STATE_UNAVAILABLE;
}

int cyw43_scan(wifi_scan_result_t *out, int max) {
    if (wifi_state < WIFI_STATE_IDLE || !out || max <= 0) return -1;

    scan_count = 0;
    scan_state = 1;

    /* escan v1 header followed by the fixed scan parameters. */
    uint8_t req[8 + 64] = {0};
    put_le32(req, 1);                /* escan version */
    put_le16(req + 4, 1);            /* start */
    put_le16(req + 6, ++scan_sync_id);
    uint8_t *params = req + 8;
    memset(params + 36, 0xFF, 6);    /* broadcast BSSID */
    params[42] = 2;                  /* any BSS type */
    put_le32(params + 44, 0xFFFFFFFF);  /* nprobes */
    put_le32(params + 48, 0xFFFFFFFF);  /* active_time */
    put_le32(params + 52, 0xFFFFFFFF);  /* passive_time */
    put_le32(params + 56, 0xFFFFFFFF);  /* home_time */
    if (iovar_set_n("escan", req, sizeof(req)) < 0) {
        printf("[WIFI] escan request failed\n");
        scan_state = 0;
        klog_save("/vibeos.log");
        return -1;
    }

    uint32_t start = hal_get_time_us();
    while (scan_state == 1 && hal_get_time_us() - start < 5000000) {
        cyw43_poll();
        sleep_ms(10);
    }
    printf("[WIFI] scan done: state=%d results=%d\n", scan_state, scan_count);
    int completed = scan_state == 2;
    scan_state = 0;
    klog_save("/vibeos.log");
    if (!completed) return -1;

    int n = scan_count < max ? scan_count : max;
    memcpy(out, scan_results, n * sizeof(wifi_scan_result_t));
    return n;
}

int cyw43_connect(const char *ssid, const char *pass) {
    if (wifi_state < WIFI_STATE_IDLE || !ssid) return -1;
    uint32_t slen = strlen(ssid);
    if (slen == 0 || slen > 32) return -1;

    int secure = pass && pass[0];
    uint32_t plen = secure ? strlen(pass) : 0;
    if (secure && (plen < 8 || plen > 64)) return -1;

    if (wifi_state == WIFI_STATE_CONNECTED) {
        cyw43_disconnect();
    }

    join_bits = secure ? 0 : JOIN_KEYED;
    join_fail = 0;
    wifi_state = WIFI_STATE_CONNECTING;

    iovar_set_u32("ampdu_ba_wsize", 8);
    ioctl_set_u32(WLC_SET_WSEC, secure ? 0x06 : 0);  /* AES+TKIP or open */
    iovar_set_u32_u32("bsscfg:sup_wpa", 0, secure ? 1 : 0);
    iovar_set_u32_u32("bsscfg:sup_wpa2_eapver", 0, 0xFFFFFFFF);
    iovar_set_u32_u32("bsscfg:sup_wpa_tmo", 0, 5000);

    if (secure) {
        uint8_t pmk[68];
        memset(pmk, 0, sizeof(pmk));
        put_le16(pmk, plen);
        put_le16(pmk + 2, 1);   /* passphrase flag */
        memcpy(pmk + 4, pass, plen);
        sleep_ms(2);
        int pmk_result = wl_ioctl(WLC_SET_WSEC_PMK, 1, pmk, sizeof(pmk), 0);
        volatile uint8_t *wipe = pmk;
        for (unsigned i = 0; i < sizeof(pmk); ++i) wipe[i] = 0;
        wipe = tx_buf;
        for (unsigned i = 0; i < sizeof(tx_buf); ++i) wipe[i] = 0;
        if (pmk_result < 0) {
            printf("[WIFI] wsec_pmk failed\n");
            wifi_state = WIFI_STATE_IDLE;
            return -1;
        }
    }

    ioctl_set_u32(WLC_SET_INFRA, 1);
    ioctl_set_u32(WLC_SET_AUTH, 0);
    iovar_set_u32("mfp", secure ? 1 : 0);
    ioctl_set_u32(WLC_SET_WPA_AUTH, secure ? 0x0080 : 0);  /* WPA2-PSK */

    uint8_t ssidbuf[36];
    memset(ssidbuf, 0, sizeof(ssidbuf));
    put_le32(ssidbuf, slen);
    memcpy(ssidbuf + 4, ssid, slen);
    if (wl_ioctl(WLC_SET_SSID, 1, ssidbuf, sizeof(ssidbuf), 0) < 0) {
        wifi_state = WIFI_STATE_IDLE;
        return -1;
    }

    printf("[WIFI] Joining \"%s\"...\n", ssid);
    uint32_t start = hal_get_time_us();
    while (hal_get_time_us() - start < 15000000) {
        cyw43_poll();
        if (join_fail) {
            printf("[WIFI] Join failed (%s)\n",
                   join_fail == 3 ? "network not found" :
                   join_fail == 4 ? "auth failed (wrong password?)" : "error");
            wifi_state = WIFI_STATE_IDLE;
            return -1;
        }
        if ((join_bits & 7) == 7) break;
        sleep_ms(10);
    }
    if ((join_bits & 7) != 7) {
        printf("[WIFI] Join timeout\n");
        wifi_state = WIFI_STATE_IDLE;
        return -1;
    }

    wifi_state = WIFI_STATE_CONNECTED;
    memcpy(cur_ssid, ssid, slen);
    cur_ssid[slen] = 0;
    printf("[WIFI] Associated with \"%s\"\n", ssid);

    if (dhcp_run(10000) < 0) {
        printf("[WIFI] DHCP failed\n");
        return -1;
    }
    return 0;
}

int cyw43_status(wifi_status_t *st) {
    if (!st) return -1;
    memset(st, 0, sizeof(*st));
    st->state = wifi_state;
    memcpy(st->ssid, cur_ssid, 33);
    st->ip = net_get_ip();
    if (wifi_state == WIFI_STATE_CONNECTED) {
        int32_t rssi = 0;
        if (wl_ioctl(WLC_GET_RSSI, 0, &rssi, 4, 0) == 0) {
            st->rssi = rssi;
        }
    }
    return 0;
}

int cyw43_disconnect(void) {
    if (wifi_state < WIFI_STATE_IDLE) return -1;
    ioctl_set_u32(WLC_DISASSOC, 0);
    wifi_state = WIFI_STATE_IDLE;
    cur_ssid[0] = 0;
    join_bits = 0;
    return 0;
}

#else /* !TARGET_PI */

int cyw43_init(void) { return -1; }
int cyw43_link_state(void){return 0;}
int cyw43_available(void) { return 0; }
int cyw43_scan(wifi_scan_result_t *out, int max) { (void)out; (void)max; return -1; }
int cyw43_connect(const char *ssid, const char *pass) { (void)ssid; (void)pass; return -1; }
int cyw43_status(wifi_status_t *st) {
    if (st) {
        memset(st, 0, sizeof(*st));
    }
    return -1;
}
int cyw43_disconnect(void) { return -1; }

const net_driver_t cyw43_net_driver = { 0, 0, 0, 0 };

#endif /* TARGET_PI */
