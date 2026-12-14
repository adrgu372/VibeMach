/*
 * VibeOS CYW43439 WiFi driver (Raspberry Pi Zero 2W)
 *
 * brcmfmac-style fullmac driver: the Broadcom firmware handles MLME and
 * the WPA2 4-way handshake; this driver does SDIO transport, firmware
 * download, SDPCM/BDC framing and ioctl/iovar control.
 */

#ifndef CYW43_H
#define CYW43_H

#include <stdint.h>
#include "net.h"

// WiFi states
#define WIFI_STATE_UNAVAILABLE 0  // driver/chip not initialized
#define WIFI_STATE_IDLE        1  // initialized, not connected
#define WIFI_STATE_CONNECTING  2
#define WIFI_STATE_CONNECTED   3

// Scan result (fixed size, shared with userspace via kapi)
typedef struct {
    char ssid[33];
    uint8_t bssid[6];
    int8_t rssi;
    uint8_t channel;
    uint8_t auth;      // 0=open 1=WEP 2=WPA 3=WPA2
} wifi_scan_result_t;

// Status (shared with userspace via kapi)
typedef struct {
    int state;
    char ssid[33];
    int rssi;
    uint32_t ip;
} wifi_status_t;

// Initialize the chip: SDIO bus, firmware download, wifi up.
// Returns 0 on success, -1 on any failure (boot continues without WiFi).
int cyw43_init(void);
/* Identify an initialized SDIO device without uploading firmware. */
int cyw43_probe_chip(void);

// net_driver_t adapter for the network stack
extern const net_driver_t cyw43_net_driver;

// Control API (also exposed through kapi)
int cyw43_available(void);
int cyw43_link_state(void);
void cyw43_cached_ssid(char s[33]);
int cyw43_scan(wifi_scan_result_t *out, int max);
int cyw43_connect(const char *ssid, const char *pass);  // join + DHCP
int cyw43_status(wifi_status_t *st);
int cyw43_disconnect(void);

#endif
