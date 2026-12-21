/*
 * USB HID Support
 * Keyboard interrupt handling, ISR, polling
 *
 * Features:
 * - Ring buffer for keyboard reports (no dropped keys)
 * - Debug counters instead of printf in ISR
 * - Watchdog for stuck transfers
 */

#include "usb_hid.h"
#include "mouse_packet.h"
#include "usb_transfer.h"
#include "dwc2_core.h"
#include "dwc2_regs.h"
#include "vm-pi-driver.h"

// ============================================================================
// Debug Statistics (safe counters, no printf in ISR)
// ============================================================================

static usb_debug_stats_t debug_stats = {0};

const usb_debug_stats_t* usb_hid_get_stats(void) {
    return &debug_stats;
}

void usb_hid_print_stats(void) {
    printf("[USB-STATS] IRQ=%u KBD=%u data=%u NAK=%u err=%u restart=%u port=%u wd=%u\n",
           debug_stats.irq_count,
           debug_stats.kbd_irq_count,
           debug_stats.kbd_data_count,
           debug_stats.kbd_nak_count,
           debug_stats.kbd_error_count,
           debug_stats.kbd_restart_count,
           debug_stats.port_irq_count,
           debug_stats.watchdog_kicks);
    printf("[USB-STATS] MOUSE: IRQ=%u data=%u NAK=%u err=%u\n",
           debug_stats.mouse_irq_count,
           debug_stats.mouse_data_count,
           debug_stats.mouse_nak_count,
           debug_stats.mouse_error_count);
}

// ============================================================================
// Keyboard Ring Buffer (ISR writes, main loop reads)
// ============================================================================

typedef struct {
    uint8_t reports[KBD_RING_SIZE][8];
    volatile int head;  // ISR writes here (producer)
    volatile int tail;  // Consumer reads here
} kbd_ring_t;

static kbd_ring_t kbd_ring = {0};

// ============================================================================
// Mouse Ring Buffer (ISR writes, main loop reads)
// ============================================================================

#define MOUSE_RING_SIZE 32
#define MOUSE_REPORT_SIZE 8  // DMA padding for boot-compatible reports
#define MOUSE_NORMALIZED_SIZE 4

typedef struct {
    uint8_t reports[MOUSE_RING_SIZE][MOUSE_NORMALIZED_SIZE];
    uint8_t lengths[MOUSE_RING_SIZE];
    volatile int head;  // ISR writes here (producer)
    volatile int tail;  // Consumer reads here
} mouse_ring_t;

static mouse_ring_t mouse_ring = {0};

// Push a report to the mouse ring buffer (called from ISR)
static inline void mouse_ring_push(const uint8_t *report,unsigned n) {
    int next = (mouse_ring.head + 1) % MOUSE_RING_SIZE;
    if (next != mouse_ring.tail) {  // Not full
        memcpy(mouse_ring.reports[mouse_ring.head], report, MOUSE_NORMALIZED_SIZE);
        mouse_ring.lengths[mouse_ring.head]=(uint8_t)n;
        mouse_ring.head = next;
    }
}

// Pop a report from the mouse ring buffer (called from main loop)
static inline int mouse_ring_pop(uint8_t *report) {
    if (mouse_ring.head == mouse_ring.tail) {
        return 0;  // Empty
    }
    unsigned n=mouse_ring.lengths[mouse_ring.tail];
    memcpy(report, mouse_ring.reports[mouse_ring.tail], MOUSE_NORMALIZED_SIZE);
    mouse_ring.tail = (mouse_ring.tail + 1) % MOUSE_RING_SIZE;
    return (int)n;
}

// Push a report to the ring buffer (called from ISR)
static inline void kbd_ring_push(const uint8_t *report) {
    int next = (kbd_ring.head + 1) % KBD_RING_SIZE;
    if (next != kbd_ring.tail) {  // Not full
        memcpy(kbd_ring.reports[kbd_ring.head], report, 8);
        kbd_ring.head = next;
    }
    // If full, drop the oldest (don't overwrite)
}

// Pop a report from the ring buffer (called from main loop)
static inline int kbd_ring_pop(uint8_t *report) {
    if (kbd_ring.head == kbd_ring.tail) {
        return 0;  // Empty
    }
    memcpy(report, kbd_ring.reports[kbd_ring.tail], 8);
    kbd_ring.tail = (kbd_ring.tail + 1) % KBD_RING_SIZE;
    return 1;
}

// ============================================================================
// DMA Buffers and State
// ============================================================================

// DMA buffer for keyboard interrupt transfers (64-byte aligned for cache)
static uint8_t __attribute__((aligned(64))) intr_dma_buffer[USB_HID_MAX_PACKET_SIZE];

// DMA buffer for mouse interrupt transfers (64-byte aligned for cache)
static uint8_t __attribute__((aligned(64))) mouse_dma_buffer[USB_HID_MAX_PACKET_SIZE];

// Data toggle for keyboard interrupt endpoint
static int keyboard_data_toggle;
static int keyboard_low_speed;

// Data toggle for mouse interrupt endpoint
static int mouse_data_toggle;
static int mouse_low_speed;
static int mouse_boot_protocol;
static unsigned mouse_wire_length,mouse_logged;

// Behind a translator, both split phases are timed in foreground context.
static uint32_t keyboard_route;
static uint32_t mouse_route;
static uint32_t keyboard_poll_at;
static uint32_t mouse_poll_at;

// Transfer state - Keyboard (channel 1)
static volatile int kbd_transfer_pending = 0;
static volatile uint32_t kbd_last_transfer_tick = 0;  // For watchdog

// Transfer state - Mouse (channel 2)
static volatile int mouse_transfer_pending = 0;
static volatile uint32_t mouse_last_transfer_tick = 0;  // For watchdog

// Release pressed keys and buttons when the active HID device changes.
static int keyboard_release_pending;
static int mouse_release_pending;

// Tick counter
static uint32_t tick_counter = 0;

// ============================================================================
// Internal Transfer Functions
// ============================================================================

static uint32_t usb_hid_hcchar(int addr, int ep, uint32_t mps, int low_speed) {
    uint32_t hcchar = mps | (ep << HCCHAR_EPNUM_SHIFT) | HCCHAR_EPDIR |
                      (HCCHAR_EPTYPE_INTR << HCCHAR_EPTYPE_SHIFT) |
                      (addr << HCCHAR_DEVADDR_SHIFT) | (1 << HCCHAR_MC_SHIFT);
    if (low_speed) hcchar |= HCCHAR_LSDEV;
    return hcchar;
}

static void usb_start_hid_in(int ch, uint32_t hcchar, int data_toggle,
                             uint8_t *buffer, uint32_t report_size) {
    uint32_t mps = hcchar & HCCHAR_MPS_MASK;
    if (HFNUM & 1) hcchar |= HCCHAR_ODDFRM;
    HCSPLT(ch) = 0;

    // DMA receives one endpoint packet. Zero the exported report so shorter
    // mouse reports have defined padding.
    memset(buffer, 0, report_size);
    clean_data_cache_range((uintptr_t)buffer, mps);

    HCINT(ch) = 0xFFFFFFFF;
    HCINTMSK(ch) = HCINT_CHHLTD | HCINT_AHBERR;
    HCDMA(ch) = arm_to_bus(buffer);
    HCCHAR(ch) = hcchar;

    uint32_t pid = data_toggle ? HCTSIZ_PID_DATA1 : HCTSIZ_PID_DATA0;
    HCTSIZ(ch) = mps | (1 << HCTSIZ_PKTCNT_SHIFT) | (pid << HCTSIZ_PID_SHIFT);
    dsb();
    HCCHAR(ch) = hcchar | HCCHAR_CHENA;
    dsb();
}

static void usb_do_keyboard_transfer(void) {
    if (HCCHAR(1) & HCCHAR_CHENA) return;

    debug_stats.kbd_restart_count++;
    kbd_transfer_pending = 1;
    kbd_last_transfer_tick = tick_counter;
    uint32_t hcchar = usb_hid_hcchar(usb_state.keyboard_addr, usb_state.keyboard_ep,
                                     usb_state.keyboard_mps, keyboard_low_speed);
    usb_start_hid_in(1, hcchar, keyboard_data_toggle, intr_dma_buffer, 8);
}

static void usb_do_mouse_transfer(void) {
    if (HCCHAR(2) & HCCHAR_CHENA) return;

    mouse_transfer_pending = 1;
    mouse_last_transfer_tick = tick_counter;
    uint32_t hcchar = usb_hid_hcchar(usb_state.mouse_addr, usb_state.mouse_ep,
                                     usb_state.mouse_mps, mouse_low_speed);
    usb_start_hid_in(2, hcchar, mouse_data_toggle, mouse_dma_buffer, MOUSE_REPORT_SIZE);
}

static void usb_keyboard_received(void) {
    keyboard_data_toggle = !keyboard_data_toggle;
    uint32_t remaining = HCTSIZ(1) & HCTSIZ_XFERSIZE_MASK;
    if (remaining <= (uint32_t)(usb_state.keyboard_mps - 8)) {
        invalidate_data_cache_range((uintptr_t)intr_dma_buffer, 8);
        kbd_ring_push(intr_dma_buffer);
        debug_stats.kbd_data_count++;
    }
}

static void usb_mouse_received(unsigned actual) {
    mouse_data_toggle = !mouse_data_toggle;
    if(actual<3 || actual>(unsigned)usb_state.mouse_mps) return;
    invalidate_data_cache_range((uintptr_t)mouse_dma_buffer, actual);
    uint8_t report[MOUSE_NORMALIZED_SIZE];
    unsigned n=usb_mouse_normalize(mouse_dma_buffer,actual,mouse_boot_protocol,report);
    if(n){
        mouse_wire_length=actual;
        mouse_ring_push(report,n);
        debug_stats.mouse_data_count++;
    }
}

// ============================================================================
// USB IRQ Handler (NO PRINTF ALLOWED!)
// ============================================================================

void usb_irq_handler(void) {
    uint32_t gintsts = GINTSTS & GINTMSK;
    debug_stats.irq_count++;

    if (gintsts & (GINTSTS_PRTINT | GINTSTS_DISCONNINT)) {
        uint32_t hprt = HPRT0;
        debug_stats.port_irq_count++;
        if (gintsts & GINTSTS_PRTINT) {
            // PRTENA is write-one-to-disable, so leave it clear on acknowledge.
            HPRT0 = hprt & ~HPRT0_PRTENA;
            dsb();
        }
        usb_root_port_event(hprt, gintsts & GINTSTS_DISCONNINT);
    }

    if ((gintsts & GINTSTS_HCHINT) && usb_state.device_connected) {
        uint32_t haint = HAINT & HAINTMSK;

        for (int ch = 1; ch <= 2; ch++) {
            if (!(haint & (1u << ch))) continue;
            uint32_t flags = HCINT(ch);
            uint32_t errors = flags & (HCINT_STALL | HCINT_XACTERR | HCINT_BBLERR | HCINT_AHBERR);
            int received = (flags & HCINT_XFERCOMPL) ||
                           ((flags & HCINT_CHHLTD) && (flags & HCINT_ACK) && !errors);
            if (ch == 1) {
                debug_stats.kbd_irq_count++;
                if (received) usb_keyboard_received();
                else if (flags & HCINT_NAK) debug_stats.kbd_nak_count++;
                else if (errors) debug_stats.kbd_error_count++;
                kbd_transfer_pending = 0;
            } else {
                debug_stats.mouse_irq_count++;
                if (received) {
                    unsigned remaining=HCTSIZ(2)&HCTSIZ_XFERSIZE_MASK;
                    unsigned mps=(unsigned)usb_state.mouse_mps;
                    usb_mouse_received(remaining<=mps?mps-remaining:0);
                }
                else if (flags & HCINT_NAK) debug_stats.mouse_nak_count++;
                else if (errors) debug_stats.mouse_error_count++;
                mouse_transfer_pending = 0;
            }
            HCINT(ch) = 0xFFFFFFFF;
        }
    }

    // Clear global interrupt status
    GINTSTS = gintsts;
}

// ============================================================================
// Public API
// ============================================================================

static usb_device_t *usb_hid_device(int current_addr, int mouse) {
    usb_device_t *first = NULL;
    if (!usb_state.device_connected) return NULL;
    for (int i = 0; i < usb_state.num_devices; i++) {
        usb_device_t *dev = &usb_state.devices[i];
        if (!dev->configured || !(mouse ? dev->mouse.number : dev->keyboard.number)) continue;
        if (dev->address == current_addr) return dev;
        if (!first) first = dev;
    }
    return first;
}

static void usb_hid_refresh_channel(int mouse) {
    int ch = mouse ? 2 : 1;
    int *addr = mouse ? &usb_state.mouse_addr : &usb_state.keyboard_addr;
    usb_device_t *dev = usb_hid_device(*addr, mouse);
    if (*addr == (dev ? dev->address : 0)) return;

    uint64_t flags = usb_irq_save();
    int was_active = *addr != 0;
    *addr = 0;
    HAINTMSK &= ~(1u << ch);
    HCINTMSK(ch) = 0;
    if (mouse) {
        mouse_transfer_pending = 0;
        mouse_ring.tail = mouse_ring.head;
        mouse_release_pending |= was_active;
        mouse_data_toggle = 0;
        mouse_boot_protocol = 0;
        mouse_wire_length=mouse_logged=0;
        mouse_route = 0;
    } else {
        kbd_transfer_pending = 0;
        kbd_ring.tail = kbd_ring.head;
        keyboard_release_pending |= was_active;
        keyboard_data_toggle = 0;
        keyboard_route = 0;
    }
    dsb();
    usb_irq_restore(flags);

    if (usb_halt_channel(ch) < 0) return;
    flags = usb_irq_save();
    HCINT(ch) = 0xFFFFFFFF;
    HCSPLT(ch) = 0;
    if (dev && usb_state.device_connected) {
        *addr = dev->address;
        uint32_t route = usb_split_route(dev->address);
        if (!route) HAINTMSK |= 1u << ch;
        if (mouse) {
            usb_state.mouse_ep = dev->mouse.number;
            usb_state.mouse_mps = dev->mouse.max_packet_size;
            mouse_boot_protocol = dev->mouse_boot_protocol;
            mouse_low_speed = dev->speed == USB_SPEED_LOW;
            usb_state.mouse_interval = dev->mouse.interval;
            mouse_route = route;
            mouse_poll_at = hal_get_time_us();
            if (!route) usb_do_mouse_transfer();
        } else {
            usb_state.keyboard_ep = dev->keyboard.number;
            usb_state.keyboard_mps = dev->keyboard.max_packet_size;
            keyboard_low_speed = dev->speed == USB_SPEED_LOW;
            usb_state.keyboard_interval = dev->keyboard.interval;
            keyboard_route = route;
            keyboard_poll_at = hal_get_time_us();
            if (!route) usb_do_keyboard_transfer();
        }
    }
    dsb();
    usb_irq_restore(flags);
}

void usb_hid_refresh(void) {
    usb_hid_refresh_channel(0);
    usb_hid_refresh_channel(1);
}

static void usb_hid_poll_split(int mouse) {
    uint32_t route = mouse ? mouse_route : keyboard_route;
    if (!route || !usb_state.device_connected) return;

    uint32_t *due = mouse ? &mouse_poll_at : &keyboard_poll_at;
    uint32_t now = hal_get_time_us();
    if ((int32_t)(now - *due) < 0) return;

    int ch = mouse ? 2 : 1;
    int interval = mouse ? usb_state.mouse_interval : usb_state.keyboard_interval;
    int addr = mouse ? usb_state.mouse_addr : usb_state.keyboard_addr;
    int ep = mouse ? usb_state.mouse_ep : usb_state.keyboard_ep;
    int low_speed = mouse ? mouse_low_speed : keyboard_low_speed;
    uint32_t mps = mouse ? usb_state.mouse_mps : usb_state.keyboard_mps;
    uint8_t *buffer = mouse ? mouse_dma_buffer : intr_dma_buffer;
    int toggle = mouse ? mouse_data_toggle : keyboard_data_toggle;
    *due = now + (interval > 0 ? interval : 10) * 1000u;

    if (usb_halt_channel(ch) < 0) return;
    memset(buffer, 0, mouse ? MOUSE_REPORT_SIZE : 8);
    clean_data_cache_range((uintptr_t)buffer, mps);
    uint32_t hcchar = usb_hid_hcchar(addr, ep, mps, low_speed);
    int rc = usb_split_packet(ch, route, hcchar, toggle ? HCTSIZ_PID_DATA1 : HCTSIZ_PID_DATA0,
                              buffer, 0);

    uint64_t flags = usb_irq_save();
    if (usb_state.device_connected) {
        if (mouse) {
            if (rc >= 0) usb_mouse_received((unsigned)rc);
            else if (rc == USB_SPLIT_NO_DATA) debug_stats.mouse_nak_count++;
            else debug_stats.mouse_error_count++;
        } else {
            if (rc >= 0) usb_keyboard_received();
            else if (rc == USB_SPLIT_NO_DATA) debug_stats.kbd_nak_count++;
            else debug_stats.kbd_error_count++;
        }
    }
    usb_irq_restore(flags);
}

void usb_hid_service(void) {
    usb_hid_poll_split(0);
    usb_hid_poll_split(1);
}

static int usb_hid_watchdog(int ch, int pending, uint32_t last_tick) {
    if (!pending) return !(HCCHAR(ch) & HCCHAR_CHENA);
    if (tick_counter - last_tick < 5) return 0;
    debug_stats.watchdog_kicks++;
    return usb_halt_channel(ch) == 0;
}

void hal_usb_keyboard_tick(void) {
    tick_counter++;
    if (!usb_state.device_connected) return;
    if (usb_state.keyboard_addr && !keyboard_route &&
        usb_hid_watchdog(1, kbd_transfer_pending, kbd_last_transfer_tick)) {
        usb_do_keyboard_transfer();
    }
    if (usb_state.mouse_addr && !mouse_route &&
        usb_hid_watchdog(2, mouse_transfer_pending, mouse_last_transfer_tick)) {
        usb_do_mouse_transfer();
    }
}

// Poll keyboard for HID report (non-blocking)
// Returns number of bytes if data available, 0 if none, -1 on error
int hal_usb_keyboard_poll(uint8_t *report, int report_len) {
    if (report_len <= 0) return 0;
    int len = report_len < 8 ? report_len : 8;
    uint64_t flags = usb_irq_save();
    if (keyboard_release_pending) {
        keyboard_release_pending = 0;
        usb_irq_restore(flags);
        memset(report, 0, len);
        return len;
    }
    if (!usb_state.initialized || !usb_state.device_connected) {
        usb_irq_restore(flags);
        return -1;
    }

    if (usb_state.keyboard_addr == 0) {
        usb_irq_restore(flags);
        return -1;
    }

    // Pop from ring buffer
    uint8_t ring_report[8];
    int received = kbd_ring_pop(ring_report);
    usb_irq_restore(flags);
    if (received) {
        memcpy(report, ring_report, len);
        return len;
    }

    return 0;  // No data available
}

// Poll mouse for HID report (non-blocking)
// Returns number of bytes if data available, 0 if none, -1 on error
int hal_usb_mouse_poll(uint8_t *report, int report_len) {
    if (report_len <= 0) return 0;
    int len = report_len < MOUSE_NORMALIZED_SIZE ? report_len : MOUSE_NORMALIZED_SIZE;
    uint64_t flags = usb_irq_save();
    if (mouse_release_pending) {
        mouse_release_pending = 0;
        usb_irq_restore(flags);
        memset(report, 0, len);
        return len<3?len:3;
    }
    if (!usb_state.initialized || !usb_state.device_connected) {
        usb_irq_restore(flags);
        return -1;
    }

    if (usb_state.mouse_addr == 0) {
        usb_irq_restore(flags);
        return -1;
    }

    // Pop from ring buffer
    uint8_t ring_report[MOUSE_NORMALIZED_SIZE];
    int received = mouse_ring_pop(ring_report);
    unsigned wire=mouse_wire_length, log=received&&!mouse_logged;
    if(log)mouse_logged=1;
    usb_irq_restore(flags);
    if (received) {
        if(log)printf("[USB] Mouse reports: wire=%u normalized=%d boot=%d\n",
                      wire,received,mouse_boot_protocol);
        if(len>received)len=received;
        memcpy(report, ring_report, len);
        return len;
    }

    return 0;  // No data available
}

// Check if mouse is available
int hal_usb_mouse_available(void) {
    return usb_state.initialized && usb_state.device_connected && usb_state.mouse_addr != 0;
}
