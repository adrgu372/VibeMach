/*
 * USB Transfer Functions
 * Control transfers and DMA handling
 */

#include "usb_transfer.h"
#include "dwc2_core.h"
#include "dwc2_regs.h"
#include "../../hal.h"
#include "../../../printf.h"
#include "../../../string.h"

// ============================================================================
// Split Transaction Support (for FS/LS devices behind HS hubs)
// ============================================================================

// Find device by address
static usb_device_t *usb_find_device(int addr) {
    for (int i = 0; i < usb_state.num_devices; i++) {
        if (usb_state.devices[i].address == addr) {
            return &usb_state.devices[i];
        }
    }
    return NULL;
}

uint32_t usb_split_route(int dev_addr) {
    if (usb_state.device_speed != USB_SPEED_HIGH) return 0;

    int hub_addr = usb_state.enum_parent_hub;
    int port = usb_state.enum_parent_port;
    int speed = usb_state.enum_speed;
    if (dev_addr) {
        const usb_device_t *dev = usb_find_device(dev_addr);
        if (!dev) return 0;
        hub_addr = dev->parent_hub;
        port = dev->parent_port;
        speed = dev->speed;
    }
    if (speed == USB_SPEED_HIGH) return 0;

    // A Full-Speed hub below a High-Speed hub uses its upstream translator.
    while (hub_addr) {
        const usb_device_t *hub = usb_find_device(hub_addr);
        if (!hub) return 0;
        if (hub->speed == USB_SPEED_HIGH) {
            return HCSPLT_SPLITENA | (port & HCSPLT_PRTADDR_MASK) |
                   (hub_addr << HCSPLT_HUBADDR_SHIFT) |
                   (HCSPLT_XACTPOS_ALL << HCSPLT_XACTPOS_SHIFT);
        }
        port = hub->parent_port;
        hub_addr = hub->parent_hub;
    }
    return 0;
}

#define USB_DMA_FATAL (HCINT_AHBERR | HCINT_STALL | HCINT_BBLERR)

static int usb_root_link_active(void) {
    const uint32_t active = HPRT0_PRTCONNSTS | HPRT0_PRTENA;
    return (HPRT0 & active) == active;
}

static uint32_t usb_wait_channel_halt(int ch, uint32_t timeout_us, uint32_t poll_us) {
    uint32_t start = hal_get_time_us();
    do {
        uint32_t flags = HCINT(ch);
        if ((flags & HCINT_CHHLTD) && !(HCCHAR(ch) & HCCHAR_CHENA)) return flags;
        if (flags & HCINT_AHBERR) break;
        usleep(poll_us);
    } while (usb_root_link_active() && hal_get_time_us() - start < timeout_us);
    uint32_t flags = HCINT(ch);
    usb_halt_channel(ch);
    // A timeout or disconnect can leave ACK set from an earlier packet.
    return flags & USB_DMA_FATAL;
}

static int usb_wait_for_dma_complete(int ch, int max_retries) {
    uint32_t flags = 0;
    uint32_t start = hal_get_time_us();
    for (int attempt = 0; attempt < max_retries && usb_root_link_active(); attempt++) {
        flags = usb_wait_channel_halt(ch, 250000, 25);
        if (flags & USB_DMA_FATAL) break;
        if (flags & HCINT_XFERCOMPL) return 0;
        if ((flags & HCINT_ACK) && !(flags & (HCINT_XACTERR | HCINT_NAK)) &&
            !(HCTSIZ(ch) & HCTSIZ_PKTCNT_MASK)) return 0;
        if (!(flags & (HCINT_NAK | HCINT_XACTERR | HCINT_FRMOVRUN | HCINT_DATATGLERR)) ||
            hal_get_time_us() - start >= 250000 || attempt + 1 >= max_retries) break;

        HCINT(ch) = 0xFFFFFFFF;
        usleep(1000);
        if (!usb_root_link_active()) break;
        HCCHAR(ch) = (HCCHAR(ch) & ~HCCHAR_CHDIS) | HCCHAR_CHENA;
        dsb();
    }

    usb_debug("[USB] Transfer failed: channel=%d hcint=%08x hcchar=%08x hctsiz=%08x\n",
              ch, flags, HCCHAR(ch), HCTSIZ(ch));
    return -1;
}

static int usb_wait_microframes(uint16_t from, uint16_t count) {
    uint32_t start = hal_get_time_us();
    while (((HFNUM - from) & HFNUM_FRAME_MASK) < count) {
        if (!usb_root_link_active() || hal_get_time_us() - start >= 2000) return -1;
        usleep(2);
    }
    return 0;
}

static uint32_t usb_split_phase(int ch, uint32_t route, uint32_t hcchar,
                                uint32_t size, uint32_t pid, uint8_t *buffer) {
    // HAINTMSK keeps polled channels out of the USB interrupt handler.
    HCINTMSK(ch) = HCINT_CHHLTD | HCINT_AHBERR;
    HCINT(ch) = 0xFFFFFFFF;
    HCSPLT(ch) = route;
    HCDMA(ch) = arm_to_bus(buffer);
    HCTSIZ(ch) = size | (1u << HCTSIZ_PKTCNT_SHIFT) | (pid << HCTSIZ_PID_SHIFT);
    dsb();
    HCCHAR(ch) = hcchar | HCCHAR_CHENA;
    dsb();
    return usb_wait_channel_halt(ch, 2000, 2);
}

int usb_split_packet(int ch, uint32_t route, uint32_t hcchar, uint32_t pid,
                     uint8_t *buffer, uint32_t out_len) {
    int periodic = ((hcchar >> HCCHAR_EPTYPE_SHIFT) & 3) == HCCHAR_EPTYPE_INTR;
    int in = (hcchar & HCCHAR_EPDIR) != 0;
    uint32_t packet_len = in ? hcchar & HCCHAR_MPS_MASK : out_len;
    hcchar &= ~(HCCHAR_MC_MASK | HCCHAR_ODDFRM);
    hcchar |= (periodic ? 3u : 1u) << HCCHAR_MC_SHIFT;

    int start_attempts = periodic ? 1 : 3;
    int complete_attempts = periodic ? 3 : 16;
    uint32_t flags = 0;
    for (int attempt = 0; attempt < start_attempts && usb_root_link_active(); attempt++) {
        uint16_t frame = HFNUM;
        // Start periodic splits early in a frame, with room for complete splits.
        // On this small HID-only schedule the channels are serviced serially.
        if (periodic && (frame & 7) >= 4 &&
            usb_wait_microframes(frame, 8 - (frame & 7)) < 0) break;

        uint32_t phase_char = hcchar;
        if (periodic && (HFNUM & 1)) phase_char |= HCCHAR_ODDFRM;
        flags = usb_split_phase(ch, route, phase_char, packet_len, pid, buffer);
        if (flags & USB_DMA_FATAL) break;
        if (!(flags & HCINT_ACK)) {
            if (flags & HCINT_NAK) {
                if (periodic) return USB_SPLIT_NO_DATA;
            } else if (!(flags & (HCINT_NYET | HCINT_XACTERR | HCINT_FRMOVRUN))) {
                break;
            }
            if (usb_wait_microframes((uint16_t)HFNUM, 1) < 0) break;
            continue;
        }

        uint16_t split_frame = HFNUM;
        uint16_t issued = split_frame;
        uint32_t complete_len = in ? packet_len : 0;
        for (int i = 0; i < complete_attempts; i++) {
            if (usb_wait_microframes(issued, i == 0 ? 2 : 1) < 0) break;
            if (periodic && ((HFNUM - split_frame) & HFNUM_FRAME_MASK) > 4) break;
            phase_char = hcchar;
            if (periodic && (HFNUM & 1)) phase_char |= HCCHAR_ODDFRM;
            flags = usb_split_phase(ch, route | HCSPLT_COMPSPLT, phase_char,
                                    complete_len, pid, buffer);
            if (flags & USB_DMA_FATAL) break;
            if (flags & HCINT_NYET) {
                issued = HFNUM;
                continue;
            }
            if (flags & HCINT_NAK) {
                if (periodic) return USB_SPLIT_NO_DATA;
                break;
            }
            if ((flags & HCINT_XFERCOMPL) || (!in && (flags & HCINT_ACK))) {
                uint32_t remaining = HCTSIZ(ch) & HCTSIZ_XFERSIZE_MASK;
                if (!in) return out_len;
                if (remaining <= complete_len) return complete_len - remaining;
            }
            break;
        }

        // After a complete-split NAK, the endpoint can be polled again. A
        // complete-split that never answered can still occupy the translator.
        if (!(flags & HCINT_NAK) || (flags & USB_DMA_FATAL)) break;
        if (usb_wait_microframes((uint16_t)HFNUM, 1) < 0) break;
    }

    if (!periodic) {
        printf("[USB] Split transfer failed: hcint=%08x tt=%08x hcchar=%08x pid=%u\n",
               flags, route, hcchar, pid);
    }
    return -1;
}

static int usb_control_split(uint32_t route, uint32_t hcchar, usb_setup_packet_t *setup,
                             void *data, int data_len, int data_in) {
    uint32_t mps = hcchar & HCCHAR_MPS_MASK;
    memcpy(dma_buffer, setup, sizeof(*setup));
    clean_data_cache_range((uintptr_t)dma_buffer, sizeof(*setup));
    if (usb_split_packet(0, route, hcchar, HCTSIZ_PID_SETUP, dma_buffer, sizeof(*setup)) < 0) {
        goto failed;
    }

    uint32_t data_char = hcchar | (data_in ? HCCHAR_EPDIR : 0);
    uint8_t *bytes = data;
    int transferred = 0;
    uint32_t pid = HCTSIZ_PID_DATA1;
    while (transferred < data_len) {
        uint32_t len = data_len - transferred;
        if (len > mps) len = mps;
        if (!data_in) memcpy(dma_buffer, bytes + transferred, len);
        clean_data_cache_range((uintptr_t)dma_buffer, mps);

        int n = usb_split_packet(0, route, data_char, pid, dma_buffer, len);
        if (n < 0 || (uint32_t)n > len) goto failed;
        if (data_in && n > 0) {
            invalidate_data_cache_range((uintptr_t)dma_buffer, mps);
            memcpy(bytes + transferred, dma_buffer, n);
        }
        transferred += n;
        if ((uint32_t)n < len) break;
        pid = pid == HCTSIZ_PID_DATA1 ? HCTSIZ_PID_DATA0 : HCTSIZ_PID_DATA1;
    }

    uint32_t status_char = hcchar | ((data_len == 0 || !data_in) ? HCCHAR_EPDIR : 0);
    clean_data_cache_range((uintptr_t)dma_buffer, mps);
    if (usb_split_packet(0, route, status_char, HCTSIZ_PID_DATA1, dma_buffer, 0) == 0) {
        return transferred;
    }

failed:
    printf("[USB] Split control request failed: addr=%u type=%02x req=%02x val=%04x index=%u\n",
           (hcchar >> HCCHAR_DEVADDR_SHIFT) & 0x7f, setup->bmRequestType,
           setup->bRequest, setup->wValue, setup->wIndex);
    return -1;
}

// Control transfer using DMA (SETUP + optional DATA + STATUS)
int usb_control_transfer(int device_addr, usb_setup_packet_t *setup,
                         void *data, int data_len, int data_in) {
    int ch = 0;  // Use channel 0 for control
    if (data_len < 0 || data_len > (int)sizeof(dma_buffer) || (data_len && !data)) return -1;

    usb_debug("[USB] Control: addr=%d req=%02x val=%04x len=%d %s\n",
              device_addr, setup->bRequest, setup->wValue, data_len,
              data_in ? "IN" : "OUT");

    // Halt channel if active
    if (usb_halt_channel(ch) < 0) return -1;

    // Configure channel for control endpoint
    // Look up device to get MPS and speed
    uint32_t mps = 64;  // Default for FS/HS
    int dev_speed = usb_state.enum_speed;

    if (device_addr == 0) {
        mps = usb_state.enum_max_packet_size;
    } else {
        // Find device in our list
        for (int i = 0; i < usb_state.num_devices; i++) {
            if (usb_state.devices[i].address == device_addr) {
                mps = usb_state.devices[i].max_packet_size;
                dev_speed = usb_state.devices[i].speed;
                break;
            }
        }
        if (mps == 0) mps = 64;
    }

    uint32_t hcchar_base = (mps & HCCHAR_MPS_MASK) |
                           (0 << HCCHAR_EPNUM_SHIFT) |         // EP0
                           (HCCHAR_EPTYPE_CTRL << HCCHAR_EPTYPE_SHIFT) |
                           (device_addr << HCCHAR_DEVADDR_SHIFT) |
                           (1 << HCCHAR_MC_SHIFT);             // 1 transaction per frame

    if (dev_speed == USB_SPEED_LOW) {
        hcchar_base |= HCCHAR_LSDEV;
    }

    uint32_t route = usb_split_route(device_addr);
    if (route) return usb_control_split(route, hcchar_base, setup, data, data_len, data_in);
    HCSPLT(ch) = 0;

    uint32_t pkt_count = ((uint32_t)data_len + mps - 1) / mps;
    // Buffer DMA programs receive capacity in whole endpoint packets.
    uint32_t dma_len = data_in ? pkt_count * mps : (uint32_t)data_len;
    if (dma_len > sizeof(dma_buffer)) return -1;

    // ========== SETUP Stage (DMA) ==========
    usb_debug("[USB] SETUP stage (DMA)...\n");

    // Copy SETUP packet to DMA buffer
    memcpy(dma_buffer, setup, 8);
    // CRITICAL: Flush CPU cache so DMA controller sees the data!
    clean_data_cache_range((uintptr_t)dma_buffer, 8);
    dsb();

    // Clear all channel interrupts
    HCINT(ch) = 0xFFFFFFFF;

    // Enable interrupts for this channel
    HCINTMSK(ch) = HCINT_XFERCOMPL | HCINT_CHHLTD | HCINT_STALL |
                   HCINT_NAK | HCINT_ACK | HCINT_XACTERR | HCINT_BBLERR | HCINT_AHBERR;

    // Set DMA address (bus address)
    HCDMA(ch) = arm_to_bus(dma_buffer);
    dsb();

    // Configure channel (OUT direction for SETUP)
    HCCHAR(ch) = hcchar_base;
    dsb();

    // Transfer size: 8 bytes, 1 packet, SETUP PID
    HCTSIZ(ch) = 8 | (1 << HCTSIZ_PKTCNT_SHIFT) | (HCTSIZ_PID_SETUP << HCTSIZ_PID_SHIFT);
    dsb();

    usb_debug("[USB] SETUP: HCDMA=%08x HCCHAR=%08x HCTSIZ=%08x\n",
              HCDMA(ch), HCCHAR(ch), HCTSIZ(ch));

    // Enable channel to start the transfer
    HCCHAR(ch) = hcchar_base | HCCHAR_CHENA;
    dsb();

    // Wait for SETUP completion
    if (usb_wait_for_dma_complete(ch, 5) < 0) {
        usb_debug("[USB] SETUP failed\n");
        return -1;
    }
    usb_debug("[USB] SETUP complete\n");

    // ========== DATA Stage (if any) ==========
    int bytes_transferred = 0;

    if (data_len > 0) {
        usb_debug("[USB] DATA stage (%d bytes, %s)...\n", data_len, data_in ? "IN" : "OUT");

        // Configure for data direction
        uint32_t data_hcchar = hcchar_base;
        if (data_in) {
            data_hcchar |= HCCHAR_EPDIR;  // IN
            // Clear DMA buffer for IN transfer
            memset(dma_buffer, 0, dma_len);
            // CLEAN (flush) zeros to RAM so buffer is zeroed before DMA writes
            // We'll invalidate AFTER the transfer to read the DMA data
            clean_data_cache_range((uintptr_t)dma_buffer, dma_len);
        } else {
            // Copy data to DMA buffer for OUT transfer
            memcpy(dma_buffer, data, data_len);
            // Flush cache so DMA controller sees the data
            clean_data_cache_range((uintptr_t)dma_buffer, data_len);
        }
        dsb();

        // Clear interrupts
        HCINT(ch) = 0xFFFFFFFF;

        // Set DMA address
        HCDMA(ch) = arm_to_bus(dma_buffer);
        dsb();

        // Configure channel
        HCCHAR(ch) = data_hcchar;
        dsb();

        // Transfer size, packet count, DATA1 PID (first data after SETUP is always DATA1)
        HCTSIZ(ch) = dma_len | (pkt_count << HCTSIZ_PKTCNT_SHIFT) |
                     (HCTSIZ_PID_DATA1 << HCTSIZ_PID_SHIFT);
        dsb();

        usb_debug("[USB] DATA: HCDMA=%08x HCCHAR=%08x HCTSIZ=%08x\n",
                  HCDMA(ch), HCCHAR(ch), HCTSIZ(ch));

        // Enable channel
        HCCHAR(ch) = data_hcchar | HCCHAR_CHENA;
        dsb();

        // Wait for completion
        if (usb_wait_for_dma_complete(ch, 10) < 0) {
            usb_debug("[USB] DATA stage failed\n");
            return -1;
        }

        if (data_in) {
            // Invalidate cache to ensure CPU reads fresh data from RAM
            invalidate_data_cache_range((uintptr_t)dma_buffer, dma_len);

            // Copy received data from DMA buffer
            // Calculate actual bytes received from HCTSIZ
            uint32_t remaining = HCTSIZ(ch) & HCTSIZ_XFERSIZE_MASK;
            if (remaining > dma_len || dma_len - remaining > (uint32_t)data_len) return -1;
            bytes_transferred = dma_len - remaining;
            if (bytes_transferred > 0) {
                memcpy(data, dma_buffer, bytes_transferred);
            }
            usb_debug("[USB] DATA IN: received %d bytes\n", bytes_transferred);
        } else {
            bytes_transferred = data_len;
            usb_debug("[USB] DATA OUT: sent %d bytes\n", bytes_transferred);
        }
    }

    // ========== STATUS Stage ==========
    usb_debug("[USB] STATUS stage...\n");

    // Status is opposite direction of data (or IN if no data)
    int status_in = (data_len > 0) ? !data_in : 1;

    uint32_t status_hcchar = hcchar_base;
    if (status_in) {
        status_hcchar |= HCCHAR_EPDIR;
    }

    // Clear interrupts
    HCINT(ch) = 0xFFFFFFFF;

    // Set DMA address (zero-length, but still need valid address)
    HCDMA(ch) = arm_to_bus(dma_buffer);
    dsb();

    // Configure channel
    HCCHAR(ch) = status_hcchar;
    dsb();

    // Zero-length packet, DATA1 PID
    HCTSIZ(ch) = 0 | (1 << HCTSIZ_PKTCNT_SHIFT) | (HCTSIZ_PID_DATA1 << HCTSIZ_PID_SHIFT);
    dsb();

    usb_debug("[USB] STATUS: HCDMA=%08x HCCHAR=%08x HCTSIZ=%08x\n",
              HCDMA(ch), HCCHAR(ch), HCTSIZ(ch));

    // Enable channel
    HCCHAR(ch) = status_hcchar | HCCHAR_CHENA;
    dsb();

    // Wait for completion
    if (usb_wait_for_dma_complete(ch, 5) < 0) {
        usb_debug("[USB] STATUS failed\n");
        return -1;
    }

    usb_debug("[USB] Control transfer complete, %d bytes\n", bytes_transferred);
    return bytes_transferred;
}
