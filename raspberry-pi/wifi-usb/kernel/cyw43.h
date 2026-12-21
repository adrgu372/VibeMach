/*
 * VibeOS CYW43439 WiFi driver (Raspberry Pi Zero 2W)
 *
 * brcmfmac-style fullmac driver: the Broadcom firmware handles MLME and
 * the WPA2 4-way handshake; this driver does SDIO transport, firmware
 * download, SDPCM/BDC framing and ioctl/iovar control.
 */

#ifndef CYW43_H
#define CYW43_H

#include "abi/wifi_calls.h"

#define WIFI_STATE_UNAVAILABLE VM_WIFI_UNAVAILABLE
#define WIFI_STATE_IDLE VM_WIFI_IDLE
#define WIFI_STATE_CONNECTING VM_WIFI_JOINING
#define WIFI_STATE_CONNECTED VM_WIFI_ASSOCIATED

typedef struct vm_wifi_ap wifi_scan_result_t;
typedef struct vm_wifi_status wifi_status_t;

/* Single-owner SDIO driver. The caller serializes control and data calls. */
void cyw43_set_board_mac(const uint8_t mac[6]);
int cyw43_init(int (*read_blob)(const char *path, uint8_t *out, unsigned capacity));
void cyw43_shutdown(void);
void cyw43_service(void);
void cyw43_get_mac(uint8_t *mac);
int cyw43_send(const void *frame, uint32_t length);
int cyw43_receive(void *frame, uint32_t capacity);
int cyw43_available(void);
int cyw43_link_state(void);
int cyw43_scan(wifi_scan_result_t *out, int max);
int cyw43_connect(const char *ssid, const char *pass);
int cyw43_status(wifi_status_t *out);
int cyw43_disconnect(void);

#endif
