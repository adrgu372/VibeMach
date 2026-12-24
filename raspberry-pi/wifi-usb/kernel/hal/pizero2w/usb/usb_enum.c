/*
 * USB Enumeration
 * Device discovery, descriptor parsing, hub support
 */

#include "usb_enum.h"
#include "usb_transfer.h"
#include "dwc2_core.h"
#include "usb_hid.h"
#include "mouse_packet.h"
#include "dwc2_regs.h"
#include "vm-pi-driver.h"

// ============================================================================
// Standard Device Requests
// ============================================================================

static int usb_get_device_descriptor(int addr, usb_device_descriptor_t *desc, uint16_t len) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x80,  // Device to host, standard, device
        .bRequest = USB_REQ_GET_DESCRIPTOR,
        .wValue = (USB_DESC_DEVICE << 8) | 0,
        .wIndex = 0,
        .wLength = len
    };

    return usb_control_transfer(addr, &setup, desc, len, 1);
}

int usb_set_address(int addr) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x00,  // Host to device, standard, device
        .bRequest = USB_REQ_SET_ADDRESS,
        .wValue = addr,
        .wIndex = 0,
        .wLength = 0
    };

    return usb_control_transfer(0, &setup, NULL, 0, 0);
}

int usb_set_configuration(int addr, int config) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x00,
        .bRequest = USB_REQ_SET_CONFIGURATION,
        .wValue = config,
        .wIndex = 0,
        .wLength = 0
    };

    return usb_control_transfer(addr, &setup, NULL, 0, 0);
}

int usb_get_configuration_descriptor(int addr, uint8_t *buf, int len) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x80,
        .bRequest = USB_REQ_GET_DESCRIPTOR,
        .wValue = (USB_DESC_CONFIGURATION << 8) | 0,
        .wIndex = 0,
        .wLength = len
    };

    return usb_control_transfer(addr, &setup, buf, len, 1);
}

// ============================================================================
// Hub-Specific Requests
// ============================================================================

int usb_get_hub_descriptor(int addr, usb_hub_descriptor_t *desc) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0xA0,  // Device to host, class, device
        .bRequest = USB_REQ_GET_DESCRIPTOR,
        .wValue = (USB_DESC_HUB << 8) | 0,
        .wIndex = 0,
        .wLength = sizeof(usb_hub_descriptor_t)
    };

    return usb_control_transfer(addr, &setup, desc, sizeof(usb_hub_descriptor_t), 1);
}

int usb_get_port_status(int hub_addr, int port, uint32_t *status) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0xA3,  // Device to host, class, other (port)
        .bRequest = USB_REQ_GET_PORT_STATUS,
        .wValue = 0,
        .wIndex = port,
        .wLength = 4
    };

    return usb_control_transfer(hub_addr, &setup, status, 4, 1);
}

int usb_set_port_feature(int hub_addr, int port, int feature) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x23,  // Host to device, class, other (port)
        .bRequest = USB_REQ_SET_PORT_FEATURE,
        .wValue = feature,
        .wIndex = port,
        .wLength = 0
    };

    return usb_control_transfer(hub_addr, &setup, NULL, 0, 0);
}

int usb_clear_port_feature(int hub_addr, int port, int feature) {
    usb_setup_packet_t setup = {
        .bmRequestType = 0x23,  // Host to device, class, other (port)
        .bRequest = USB_REQ_CLEAR_PORT_FEATURE,
        .wValue = feature,
        .wIndex = port,
        .wLength = 0
    };

    return usb_control_transfer(hub_addr, &setup, NULL, 0, 0);
}

// ============================================================================
// Hub Enumeration
// ============================================================================

static int usb_enumerate_device_at(int parent_addr, int port, int speed);

static int usb_fs_port_lacks_low_speed_preamble(void) {
    uint32_t phy = GHWCFG2;
    return usb_state.device_speed == USB_SPEED_FULL &&
           (phy & GHWCFG2_FS_PHY_MASK) == GHWCFG2_FS_PHY_DEDICATED &&
           (phy & GHWCFG2_HS_PHY_MASK) == GHWCFG2_HS_PHY_UTMI;
}

static int child_address(int hub, int port) {
    for (int i = 0; i < usb_state.num_devices; i++) {
        const usb_device_t *dev = &usb_state.devices[i];
        if (dev->parent_hub == hub && dev->parent_port == port) return dev->address;
    }
    return 0;
}

/* Called with IRQs masked so HID polling sees a consistent device list. */
static void remove_device_tree(int addr) {
    for (int i = usb_state.num_devices - 1; i >= 0; i--) {
        if (usb_state.devices[i].parent_hub == addr) {
            remove_device_tree(usb_state.devices[i].address);
        }
    }

    for (int i = 0; i < usb_state.num_devices; i++) {
        if (usb_state.devices[i].address == addr) {
            usb_state.num_devices--;
            memmove(&usb_state.devices[i], &usb_state.devices[i + 1],
                    (usb_state.num_devices - i) * sizeof(usb_device_t));
            return;
        }
    }
}

static void clear_hub_changes(int hub, int port, uint32_t status) {
    if (status & USB_PORT_CHANGE_CONNECTION)
        usb_clear_port_feature(hub, port, USB_PORT_FEAT_C_CONNECTION);
    if (status & USB_PORT_CHANGE_ENABLE)
        usb_clear_port_feature(hub, port, USB_PORT_FEAT_C_ENABLE);
    if (status & USB_PORT_CHANGE_OVERCURRENT)
        usb_clear_port_feature(hub, port, USB_PORT_FEAT_C_OVER_CURRENT);
    if (status & USB_PORT_CHANGE_RESET)
        usb_clear_port_feature(hub, port, USB_PORT_FEAT_C_RESET);
}

static int usb_attach_hub_port(int hub, int port, uint8_t *blocked) {
    if (usb_state.num_devices >= MAX_USB_DEVICES) return -1;

    uint32_t status;
    if (usb_set_port_feature(hub, port, USB_PORT_FEAT_RESET) < 0) {
        printf("[USB] Reset request failed at hub %d port %d\n", hub, port);
        return -1;
    }

    for (int i = 0; i < 20; i++) {
        msleep(10);
        if (usb_get_port_status(hub, port, &status) != sizeof(status)) {
            printf("[USB] Cannot read hub %d port %d during reset\n", hub, port);
            return -1;
        }
        if (!(status & USB_PORT_STAT_CONNECTION) || (status & USB_PORT_CHANGE_CONNECTION)) return -1;
        if (!(status & USB_PORT_STAT_RESET)) break;
    }

    clear_hub_changes(hub, port, status);
    if ((status & (USB_PORT_STAT_ENABLE | USB_PORT_STAT_RESET)) != USB_PORT_STAT_ENABLE) {
        printf("[USB] Hub %d port %d did not enable after reset (status %08x)\n",
               hub, port, status);
        return -1;
    }

    int speed = USB_SPEED_FULL;
    if (status & USB_PORT_STAT_LOW_SPEED) speed = USB_SPEED_LOW;
    else if (status & USB_PORT_STAT_HIGH_SPEED) speed = USB_SPEED_HIGH;
    if (speed == USB_SPEED_LOW && usb_fs_port_lacks_low_speed_preamble()) {
        printf("[USB] Low-Speed device at hub %d port %d requires a High-Speed hub on this controller\n",
               hub, port);
        *blocked = 1;
        return -1;
    }

    msleep(20);
    if (usb_enumerate_device_at(hub, port, speed) < 0) {
        // Keep a device with an incomplete address assignment off the bus.
        usb_clear_port_feature(hub, port, USB_PORT_FEAT_ENABLE);
        printf("[USB] Enumeration failed at hub %d port %d (speed %d, status %08x)\n",
               hub, port, speed, status);
        return -1;
    }
    printf("[USB] Attached at hub %d port %d (speed %d)\n", hub, port, speed);
    return 0;
}

static void usb_power_hub(usb_device_t *hub, uint32_t power_ms) {
    for (int port = 1; port <= hub->hub_ports; port++) {
        if (usb_set_port_feature(hub->address, port, USB_PORT_FEAT_POWER) < 0) {
            printf("[USB] Port power request failed at hub %d port %d\n", hub->address, port);
        }
    }
    if (power_ms < 100) power_ms = 100;
    hub->hub_power_ready_at = (hal_get_time_us() + power_ms * 1000) | 1u;
}

void usb_poll_hubs(void) {
    // Check one downstream port per service interval.
    static int hub_slot;
    static int port = 1;
    int count = usb_state.num_devices;
    for (int i = 0; i < count; i++) {
        if (hub_slot >= count) {
            hub_slot = 0;
            port = 1;
        }
        usb_device_t *hub = &usb_state.devices[hub_slot];
        if (hub->hub_power_ready_at && (int32_t)(hal_get_time_us() - hub->hub_power_ready_at) >= 0) {
            hub->hub_power_ready_at = 0;
        }
        if (port <= hub->hub_ports && !hub->hub_power_ready_at) {
            int addr = hub->address;
            int current_port = port++;
            uint32_t status;
            if (usb_get_port_status(addr, current_port, &status) != sizeof(status)) return;

            int child = child_address(addr, current_port);
            int connected = status & USB_PORT_STAT_CONNECTION;
            if (child && (!connected || !(status & USB_PORT_STAT_ENABLE) ||
                          (status & USB_PORT_CHANGE_CONNECTION))) {
                uint64_t flags = usb_irq_save();
                remove_device_tree(child);
                usb_irq_restore(flags);
                usb_hid_refresh();
                printf("[USB] Detached from hub %d port %d\n", addr, current_port);
                child = 0;
            }

            clear_hub_changes(addr, current_port, status);
            uint32_t *ready_at = &hub->port_ready_at[current_port - 1];
            uint8_t *blocked = &hub->port_low_speed_blocked[current_port - 1];
            if (!connected || child || (status & USB_PORT_STAT_OVERCURRENT)) {
                *ready_at = 0;
                *blocked = 0;
            } else if ((status & USB_PORT_STAT_LOW_SPEED) && usb_fs_port_lacks_low_speed_preamble()) {
                if (!*blocked || (status & USB_PORT_CHANGE_CONNECTION)) {
                    printf("[USB] Low-Speed device at hub %d port %d requires a High-Speed hub on this controller\n",
                           addr, current_port);
                }
                *blocked = 1;
                *ready_at = 0;
            } else if (!*ready_at || (status & USB_PORT_CHANGE_CONNECTION)) {
                // Debounce each port independently, then continue scanning the hub.
                *blocked = 0;
                *ready_at = (hal_get_time_us() + 100000) | 1u;
            } else if (usb_state.device_connected && !*blocked &&
                       (int32_t)(hal_get_time_us() - *ready_at) >= 0) {
                int result = usb_attach_hub_port(addr, current_port, blocked);
                *ready_at = result == 0 ? 0 : (hal_get_time_us() + 1000000) | 1u;
            }
            return;
        }
        hub_slot++;
        port = 1;
    }
}

// ============================================================================
// Device Enumeration
// ============================================================================

static int usb_allocate_address(void) {
    for (;;) {
        int addr = usb_state.next_address % 127 + 1;
        usb_state.next_address = addr;
        int i = 0;
        while (i < usb_state.num_devices && usb_state.devices[i].address != addr) i++;
        if (i == usb_state.num_devices) return addr;
    }
}

static int usb_enumerate_device_at(int parent_addr, int port, int speed) {
    usb_debug("[USB] Enumerating device (parent=%d, port=%d, speed=%d)...\n",
              parent_addr, port, speed);

    if (usb_state.num_devices >= MAX_USB_DEVICES) {
        usb_debug("[USB] Too many devices!\n");
        return -1;
    }

    // The first eight bytes contain bMaxPacketSize0, even on an 8-byte EP0.
    usb_device_descriptor_t desc;
    memset(&desc, 0, sizeof(desc));

    // Set enumeration context for address 0 split routing
    // (needed when enumerating FS/LS devices behind HS hubs)
    usb_state.enum_parent_hub = parent_addr;
    usb_state.enum_parent_port = port;
    usb_state.enum_speed = speed;
    usb_state.enum_max_packet_size = speed == USB_SPEED_LOW ? 8 : 64;

    int ret = usb_get_device_descriptor(0, &desc, 8);
    if (ret < 8) {
        printf("[USB] Cannot read first 8 descriptor bytes (hub %d port %d, got %d)\n",
               parent_addr, port, ret);
        goto failed_default_address;
    }

    uint8_t mps = desc.bMaxPacketSize0;
    if (desc.bDescriptorType != USB_DESC_DEVICE ||
        (mps != 8 && mps != 16 && mps != 32 && mps != 64) ||
        (speed == USB_SPEED_LOW && mps != 8) || (speed == USB_SPEED_HIGH && mps != 64)) {
        printf("[USB] Invalid device descriptor header (type %u, EP0 packet %u, speed %d)\n",
               desc.bDescriptorType, mps, speed);
        goto failed_default_address;
    }
    usb_state.enum_max_packet_size = mps;

    // Assign address
    int new_addr = usb_allocate_address();
    msleep(10);

    ret = usb_set_address(new_addr);
    if (ret < 0) {
        printf("[USB] SET_ADDRESS %d failed (hub %d port %d, EP0 packet %u)\n",
               new_addr, parent_addr, port, mps);
        goto failed_default_address;
    }
    msleep(10);

    // Create device entry
    usb_device_t *dev = &usb_state.devices[usb_state.num_devices];
    *dev = (usb_device_t){
        .address = new_addr,
        .speed = speed,
        .max_packet_size = mps,
        .parent_hub = parent_addr,
        .parent_port = port,
    };
    usb_state.num_devices++;

    // Clear enumeration context (device now has an address in device list)
    usb_state.enum_parent_hub = 0;
    usb_state.enum_parent_port = 0;

    // Get full device descriptor at new address
    ret = usb_get_device_descriptor(new_addr, &desc, sizeof(desc));
    if (ret != (int)sizeof(desc) || desc.bDescriptorType != USB_DESC_DEVICE) {
        printf("[USB] Cannot read full device descriptor at address %d (EP0 packet %u, got %d bytes)\n",
               new_addr, mps, ret);
        goto failed;
    }

    usb_info("[USB] Device %d: class=%u VID=%04x PID=%04x speed=%d\n",
             new_addr, desc.bDeviceClass, desc.idVendor, desc.idProduct, speed);

    // Get configuration descriptor
    uint8_t config_buf[256];
    usb_config_descriptor_t header;
    ret = usb_get_configuration_descriptor(new_addr, (uint8_t *)&header, sizeof(header));
    int config_len = sizeof(config_buf);
    if (ret == (int)sizeof(header) && header.bDescriptorType == USB_DESC_CONFIGURATION &&
        header.wTotalLength >= sizeof(header) && header.wTotalLength <= sizeof(config_buf)) {
        config_len = header.wTotalLength;
    }
    ret = usb_get_configuration_descriptor(new_addr, config_buf, config_len);
    if (ret < (int)sizeof(usb_config_descriptor_t)) {
        printf("[USB] Cannot read configuration at address %d (got %d bytes)\n", new_addr, ret);
        goto failed;
    }

    usb_config_descriptor_t *config = (usb_config_descriptor_t *)config_buf;
    usb_debug("[USB] Config: %d interfaces, total length %d\n",
              config->bNumInterfaces, config->wTotalLength);

    // Check if this is a hub (device class or interface class)
    int is_hub = (desc.bDeviceClass == USB_CLASS_HUB);
    int found_keyboard = 0;
    int keyboard_ep = 0;
    int keyboard_mps = 8;
    int keyboard_interval = 10;
    int keyboard_interface = 0;

    int found_mouse = 0;
    int mouse_ep = 0;
    int mouse_mps = 8;
    int mouse_interval = 10;
    int mouse_interface = 0;

    // Track current interface type for endpoint assignment
    // 0 = none/unknown, 1 = keyboard, 2 = mouse
    int current_iface_type = 0;
    uint16_t max_mps = USB_HID_MAX_PACKET_SIZE;
    if (speed == USB_SPEED_FULL) max_mps = 64;
    if (speed == USB_SPEED_LOW) max_mps = 8;

    // Parse interfaces
    int limit = ret < config->wTotalLength ? ret : config->wTotalLength;
    int offset = config->bLength;
    while (offset + 2 <= limit) {
        uint8_t len = config_buf[offset];
        if (len < 2 || offset + len > limit) break;

        uint8_t type = config_buf[offset + 1];

        if (type == USB_DESC_INTERFACE && len >= sizeof(usb_interface_descriptor_t)) {
            usb_interface_descriptor_t *iface = (usb_interface_descriptor_t *)&config_buf[offset];
            usb_debug("[USB] Interface %d: Class=%d SubClass=%d Protocol=%d\n",
                      iface->bInterfaceNumber, iface->bInterfaceClass,
                      iface->bInterfaceSubClass, iface->bInterfaceProtocol);

            // Reset current interface type
            current_iface_type = 0;

            if (iface->bInterfaceClass == USB_CLASS_HUB) {
                is_hub = 1;
            } else if (iface->bInterfaceClass == USB_CLASS_HID) {
                if (iface->bInterfaceProtocol == USB_HID_PROTOCOL_KEYBOARD) {
                    // Only capture first keyboard
                    if (!found_keyboard) {
                        usb_info("[USB] Found HID boot keyboard!\n");
                        found_keyboard = 1;
                        keyboard_interface = iface->bInterfaceNumber;
                        current_iface_type = 1;  // Next endpoint is for keyboard
                    } else {
                        usb_debug("[USB] Skipping additional keyboard interface %d\n",
                                  iface->bInterfaceNumber);
                    }
                } else if (iface->bInterfaceProtocol == USB_HID_PROTOCOL_MOUSE) {
                    // Only capture first mouse
                    if (!found_mouse) {
                        usb_info("[USB] Found HID boot mouse!\n");
                        found_mouse = 1;
                        mouse_interface = iface->bInterfaceNumber;
                        current_iface_type = 2;  // Next endpoint is for mouse
                    } else {
                        usb_debug("[USB] Skipping additional mouse interface %d\n",
                                  iface->bInterfaceNumber);
                    }
                }
            }
        } else if (type == USB_DESC_ENDPOINT && len >= sizeof(usb_endpoint_descriptor_t)) {
            usb_endpoint_descriptor_t *ep = (usb_endpoint_descriptor_t *)&config_buf[offset];
            uint16_t mps = ep->wMaxPacketSize & HCCHAR_MPS_MASK;
            // Only interested in interrupt IN endpoints
            if ((ep->bmAttributes & 0x03) == 3 && (ep->bEndpointAddress & 0x80) && mps <= max_mps) {
                // Assign endpoint to current interface type
                if (current_iface_type == 1 && keyboard_ep == 0 && mps >= 8) {
                    keyboard_ep = ep->bEndpointAddress & 0x0F;
                    keyboard_mps = mps;
                    keyboard_interval = ep->bInterval;
                    usb_info("[USB] Keyboard interrupt EP: %d, MPS=%d, interval=%d\n",
                              keyboard_ep, keyboard_mps, keyboard_interval);
                } else if (current_iface_type == 2 && mouse_ep == 0 && mps >= 3) {
                    mouse_ep = ep->bEndpointAddress & 0x0F;
                    mouse_mps = mps;
                    mouse_interval = ep->bInterval;
                    usb_info("[USB] Mouse interrupt EP: %d, MPS=%d, interval=%d\n",
                              mouse_ep, mouse_mps, mouse_interval);
                }
            }
        }

        offset += len;
    }

    // Set configuration
    ret = usb_set_configuration(new_addr, config->bConfigurationValue);
    if (ret < 0) {
        printf("[USB] SET_CONFIGURATION failed at address %d\n", new_addr);
        goto failed;
    }

    usb_debug("[USB] Device %d configured!\n", new_addr);

    // Handle hub
    if (is_hub) {
        dev->is_hub = 1;

        // Get hub descriptor
        usb_hub_descriptor_t hub_desc;
        ret = usb_get_hub_descriptor(new_addr, &hub_desc);
        if (ret >= 7) {
            dev->hub_ports = hub_desc.bNbrPorts;
            if (dev->hub_ports > USB_MAX_HUB_PORTS) dev->hub_ports = USB_MAX_HUB_PORTS;
            usb_info("[USB] Hub has %d ports\n", dev->hub_ports);

            usb_power_hub(dev, 2u * hub_desc.bPwrOn2PwrGood);
        } else {
            printf("[USB] Cannot read hub descriptor at address %d (got %d bytes)\n", new_addr, ret);
            goto failed;
        }
    }

    // Save keyboard info and configure HID protocol
    if (found_keyboard && keyboard_ep > 0) {
        dev->keyboard = (usb_hid_endpoint_t){keyboard_ep, keyboard_mps, keyboard_interval};

        // SET_PROTOCOL: Switch to Boot Protocol (0) for simple 8-byte reports
        // This is CRITICAL - without it, keyboard stays in Report Protocol mode
        usb_setup_packet_t set_protocol = {
            .bmRequestType = 0x21,  // Host to device, Class, Interface
            .bRequest = USB_HID_SET_PROTOCOL,
            .wValue = USB_HID_PROTOCOL_BOOT,  // 0 = Boot Protocol
            .wIndex = keyboard_interface,
            .wLength = 0
        };
        ret = usb_control_transfer(new_addr, &set_protocol, NULL, 0, 0);
        if (ret < 0) {
            usb_info("[USB] SET_PROTOCOL failed (may be OK for boot keyboards)\n");
        } else {
            usb_info("[USB] SET_PROTOCOL to Boot Protocol OK\n");
        }

        // SET_IDLE: Set idle rate to 0 (only report on change)
        // This reduces USB traffic - keyboard only sends data when key state changes
        usb_setup_packet_t set_idle = {
            .bmRequestType = 0x21,  // Host to device, Class, Interface
            .bRequest = USB_HID_SET_IDLE,
            .wValue = 0,  // Idle rate = 0 (indefinite)
            .wIndex = keyboard_interface,
            .wLength = 0
        };
        ret = usb_control_transfer(new_addr, &set_idle, NULL, 0, 0);
        if (ret < 0) {
            usb_debug("[USB] SET_IDLE failed (OK, not all keyboards support it)\n");
        } else {
            usb_debug("[USB] SET_IDLE OK\n");
        }

        usb_info("[USB] Keyboard ready at addr %d EP %d\n", new_addr, keyboard_ep);
    }

    // Save mouse info and configure HID protocol
    if (found_mouse && mouse_ep > 0) {
        dev->mouse = (usb_hid_endpoint_t){mouse_ep, mouse_mps, mouse_interval};

        usb_info("[USB] Mouse: addr=%d iface=%d ep=%d mps=%d\n",
                 new_addr, mouse_interface, mouse_ep, mouse_mps);

        // Keep the mouse in Report Protocol: Wheel and extended axes are
        // not guaranteed in the 3-byte Boot Protocol. Parse its descriptor
        // below to locate X, Y, wheel and buttons regardless of report ID,
        // bit offsets or axis width.
        usb_setup_packet_t set_protocol = {
            .bmRequestType = 0x21,  // Host to device, Class, Interface
            .bRequest = USB_HID_SET_PROTOCOL,
            .wValue = USB_HID_PROTOCOL_REPORT,
            .wIndex = mouse_interface,
            .wLength = 0
        };
        ret = usb_control_transfer(new_addr, &set_protocol, NULL, 0, 0);
        dev->mouse_boot_protocol = 0;
        if (ret < 0) {
            usb_info("[USB] Mouse SET_PROTOCOL(REPORT iface=%d) failed: %d\n", mouse_interface, ret);
        } else {
            usb_info("[USB] Mouse SET_PROTOCOL(REPORT iface=%d) OK\n", mouse_interface);
        }
        {
            uint8_t report_desc[256];
            usb_setup_packet_t get_hid = {
                .bmRequestType = 0x81,
                .bRequest = USB_REQ_GET_DESCRIPTOR,
                .wValue = (USB_DESC_HID_REPORT << 8),
                .wIndex = mouse_interface,
                .wLength = sizeof(report_desc)
            };
            int hlen = usb_control_transfer(new_addr, &get_hid, report_desc, sizeof(report_desc), 1);
            if (hlen > 0 && usb_mouse_parse_layout(report_desc, hlen, &dev->mouse_layout)) {
                usb_mouse_layout_t *ml = &dev->mouse_layout;
                usb_info("[USB] Mouse layout id=%d buttons=%d/%d x=%d/%d%s y=%d/%d%s wheel=%d/%d%s bits=%d\n",
                         ml->report_id, ml->buttons_count, ml->buttons_bit,
                         ml->x_bits, ml->x_bit, ml->x_signed ? "s" : "u",
                         ml->y_bits, ml->y_bit, ml->y_signed ? "s" : "u",
                         ml->wheel_bits, ml->wheel_bit, ml->wheel_signed ? "s" : "u", ml->bits);
            } else {
                dev->mouse_layout.valid = 0;
                usb_info("[USB] Mouse HID report descriptor unavailable/unparsed (%d bytes); using standard layout\n", hlen);
            }
        }

        // SET_IDLE: Set idle rate to 0 (only report on change)
        usb_setup_packet_t set_idle = {
            .bmRequestType = 0x21,  // Host to device, Class, Interface
            .bRequest = USB_HID_SET_IDLE,
            .wValue = 0,  // Idle rate = 0 (indefinite)
            .wIndex = mouse_interface,
            .wLength = 0
        };
        ret = usb_control_transfer(new_addr, &set_idle, NULL, 0, 0);
        if (ret < 0) {
            usb_debug("[USB] Mouse SET_IDLE failed (OK)\n");
        } else {
            usb_debug("[USB] Mouse SET_IDLE OK\n");
        }

        usb_info("[USB] Mouse ready at addr %d EP %d\n", new_addr, mouse_ep);
    } else if (found_mouse && mouse_ep == 0) {
        usb_info("[USB] Mouse interface found but no endpoint!\n");
    }

    dev->configured = 1;
    return 0;

failed:
    usb_state.num_devices--;
    return -1;

failed_default_address:
    usb_state.enum_parent_hub = 0;
    usb_state.enum_parent_port = 0;
    return -1;
}

// Main enumeration entry point (for root device)
int usb_enumerate_device(void) {
    return usb_enumerate_device_at(0, 0, usb_state.device_speed);
}
