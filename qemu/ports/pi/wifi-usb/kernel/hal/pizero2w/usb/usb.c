/*
 * USB Driver Main Entry Point
 * Raspberry Pi Zero 2W DWC2 USB Host Controller
 *
 * This file ties together:
 * - dwc2_core: Low-level PHY, reset, cache, mailbox
 * - usb_transfer: Control transfers and DMA
 * - usb_enum: Device enumeration and hub support
 * - usb_hid: Keyboard interrupt handling
 */

#include "dwc2_core.h"
#include "dwc2_regs.h"
#include "usb_enum.h"
#include "usb_hid.h"
#include "../../hal.h"
#include "../../../printf.h"

// IRQ number for USB on Pi
#define IRQ_VC_USB  17  // VideoCore bank1 IRQ 9

#define USB_CONNECT_DEBOUNCE_US 100000u
#define USB_RETRY_US 1000000u
#define USB_HUB_POLL_US 25000u

static volatile uint32_t root_changes;
static uint32_t observed_changes;
static uint32_t root_retry_at;
static uint32_t last_hub_poll;
static int root_present;
static int service_running;

void usb_root_port_event(uint32_t port, int disconnected) {
    if (disconnected || (port & HPRT0_PRTCONNDET) ||
        (usb_state.device_connected &&
         (!(port & HPRT0_PRTENA) || (port & HPRT0_PRTOVRCURRACT)))) {
        usb_state.device_connected = 0;
        HAINTMSK = 0;
        root_changes++;
    }
}

static void usb_forget_root(void) {
    uint64_t flags = usb_irq_save();
    usb_state.device_connected = 0;
    usb_state.num_devices = 0;
    usb_state.next_address = 0;
    usb_irq_restore(flags);
    usb_hid_refresh();
}

static void usb_service_root(void) {
    uint32_t change = root_changes;
    uint32_t port = HPRT0;
    int present = (port & HPRT0_PRTCONNSTS) != 0;
    if (change != observed_changes || present != root_present ||
        (usb_state.device_connected && !(port & HPRT0_PRTENA))) {
        if (usb_state.num_devices) printf("[USB] Root device detached\n");
        usb_forget_root();
        observed_changes = change;
        root_present = present;
        root_retry_at = hal_get_time_us() + USB_CONNECT_DEBOUNCE_US;
    }

    if (!root_present || usb_state.device_connected || (port & HPRT0_PRTOVRCURRACT) ||
        (int32_t)(hal_get_time_us() - root_retry_at) < 0) return;

    int result = usb_port_reset();
    if (result == 0 && root_changes == change) result = usb_enumerate_device();

    uint64_t flags = usb_irq_save();
    port = HPRT0;
    const uint32_t ready = HPRT0_PRTCONNSTS | HPRT0_PRTENA;
    int attached = result == 0 && change == root_changes && (port & ready) == ready &&
                   !(port & (HPRT0_PRTCONNDET | HPRT0_PRTOVRCURRACT));
    if (attached) usb_state.device_connected = 1;
    usb_irq_restore(flags);
    if (attached) {
        printf("[USB] Root device attached\n");
        return;
    }

    usb_forget_root();
    root_retry_at = hal_get_time_us() + USB_RETRY_US;
    if (root_changes == change && (port & HPRT0_PRTCONNSTS)) {
        printf("[USB] Root enumeration failed (HPRT0=%08x), will retry\n", port);
    }
}

void hal_usb_service(void) {
    // Control transfers use the shared channel 0 and may sleep. Serialize
    // callers across the foreground processes and skip interrupt context.
    uint64_t flags = usb_irq_save();
    if ((flags & (1u << 7)) || !usb_state.initialized || service_running) {
        usb_irq_restore(flags);
        return;
    }
    service_running = 1;
    usb_irq_restore(flags);

    usb_service_root();
    uint32_t now = hal_get_time_us();
    if (usb_state.device_connected && now - last_hub_poll >= USB_HUB_POLL_US) {
        last_hub_poll = now;
        usb_poll_hubs();
    }
    usb_hid_refresh();
    usb_hid_service();

    flags = usb_irq_save();
    service_running = 0;
    usb_irq_restore(flags);
}

int hal_usb_init(void) {
    printf("[USB] Initializing DWC2 USB controller...\n");

    if (usb_set_power(1) < 0) return -1;
    msleep(100);
    if (usb_core_reset() < 0 || usb_init_host() < 0 || usb_port_power_on() < 0) {
        return -1;
    }

    // Keep connection detection armed with or without a device on the port.
    HAINTMSK = 0;
    HPRT0 = HPRT0 & ~HPRT0_PRTENA;
    GINTSTS = GINTSTS_DISCONNINT | GINTSTS_CONIDSTSCHNG;
    hal_irq_register_handler(IRQ_VC_USB, usb_irq_handler);
    hal_irq_enable_irq(IRQ_VC_USB);
    usb_state.initialized = 1;
    GAHBCFG |= GAHBCFG_GLBL_INTR_EN;
    dsb();

    printf("[USB] Host ready for hotplug (GHWCFG2=%08x)\n", GHWCFG2);
    hal_usb_service();
    if (root_present) {
        msleep(USB_CONNECT_DEBOUNCE_US / 1000 + 10);
        hal_usb_service();
    }
    return 0;
}

// USB Device List
int hal_usb_get_device_count(void) {
    hal_usb_service();
    uint64_t flags = usb_irq_save();
    int count = 0;
    if (usb_state.device_connected) {
        for (int i = 0; i < usb_state.num_devices; i++) {
            count += usb_state.devices[i].configured != 0;
        }
    }
    usb_irq_restore(flags);
    return count;
}

int hal_usb_get_device_info(int idx, uint16_t *vid, uint16_t *pid,
                            char *name, int name_len) {
    if (idx < 0) return -1;

    uint64_t flags = usb_irq_save();
    const usb_device_t *dev = NULL;
    if (usb_state.device_connected) {
        for (int i = 0; i < usb_state.num_devices; i++) {
            if (usb_state.devices[i].configured && idx-- == 0) {
                dev = &usb_state.devices[i];
                break;
            }
        }
    }
    if (!dev) {
        usb_irq_restore(flags);
        return -1;
    }
    const char *desc = "USB Device";
    if (dev->is_hub) desc = "USB Hub";
    else if (dev->keyboard.number) desc = "USB Keyboard";
    else if (dev->mouse.number) desc = "USB Mouse";
    usb_irq_restore(flags);

    // VID/PID not stored in current implementation - return 0
    if (vid) *vid = 0;
    if (pid) *pid = 0;

    // Generate name from device type
    if (name && name_len > 0) {
        // Copy name
        int i;
        for (i = 0; desc[i] && i < name_len - 1; i++) {
            name[i] = desc[i];
        }
        name[i] = '\0';
    }

    return 0;
}

#ifdef PI_DEBUG_MODE
// USB Keyboard Debug Loop - for debugging USB keyboard on real hardware
void usb_keyboard_debug_loop(void) {
    printf("[DEBUG] USB Keyboard Debug Loop\n");
    printf("[DEBUG] Keyboard: addr=%d EP=%d MPS=%d\n",
           usb_state.keyboard_addr, usb_state.keyboard_ep,
           usb_state.keyboard_mps);

    printf("[DEBUG] Press keys - watching for HID reports...\n");
    printf("[DEBUG] Legend: . = poll, [HID] = data received\n\n");

    uint8_t report[8];
    int loop = 0;

    while (1) {
        int ret = hal_usb_keyboard_poll(report, 8);
        loop++;

        // Print status every 1000 polls
        if (loop % 1000 == 0) {
            printf(".");  // Show we're alive
        }

        // Print detailed stats every 10000 polls
        if (loop % 10000 == 0) {
            printf("\n");
            usb_hid_print_stats();
        }

        if (ret > 0) {
            // Got data! Print hex dump
            printf("\n[HID] Got %d bytes: ", ret);
            for (int i = 0; i < 8; i++) {
                printf("%02x ", report[i]);
            }
            printf("\n");

            // Decode modifiers
            if (report[0]) {
                printf("  Mods: ");
                if (report[0] & 0x22) printf("SHIFT ");
                if (report[0] & 0x11) printf("CTRL ");
                if (report[0] & 0x44) printf("ALT ");
                if (report[0] & 0x88) printf("GUI ");
                printf("\n");
            }

            // Show keycodes
            for (int i = 2; i < 8; i++) {
                if (report[i]) {
                    printf("  Key[%d]: 0x%02x", i-2, report[i]);
                    // Common HID codes
                    if (report[i] >= 0x04 && report[i] <= 0x1D) {
                        printf(" (%c)", 'a' + report[i] - 0x04);
                    } else if (report[i] == 0x28) {
                        printf(" (Enter)");
                    } else if (report[i] == 0x2C) {
                        printf(" (Space)");
                    } else if (report[i] == 0x2A) {
                        printf(" (Backspace)");
                    }
                    printf("\n");
                }
            }
        }
        // ret == 0 means no data - normal, don't print

        // Small delay between polls (roughly 10ms)
        for (volatile int i = 0; i < 100000; i++);
    }
}
#endif
