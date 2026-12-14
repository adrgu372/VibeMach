/*
 * USB Transfer Functions
 * Control transfers and DMA handling
 */

#ifndef USB_TRANSFER_H
#define USB_TRANSFER_H

#include <stdint.h>
#include "usb_types.h"

// Transaction translator route (zero for a device reached directly).
uint32_t usb_split_route(int dev_addr);
#define USB_SPLIT_NO_DATA (-2)
int usb_split_packet(int ch, uint32_t route, uint32_t hcchar, uint32_t pid,
                     uint8_t *buffer, uint32_t out_len);

// Control transfer (SETUP + optional DATA + STATUS)
int usb_control_transfer(int device_addr, usb_setup_packet_t *setup,
                         void *data, int data_len, int data_in);

#endif // USB_TRANSFER_H
