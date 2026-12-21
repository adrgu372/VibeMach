#ifndef VIBEMACH_WIFI_CALLS_H
#define VIBEMACH_WIFI_CALLS_H

#include <stdint.h>

enum vm_wifi_call { VM_SYS_WIFI_STATUS = 114, VM_SYS_WIFI_SCAN, VM_SYS_WIFI_JOIN, VM_SYS_WIFI_LEAVE, VM_SYS_WIFI_INIT=223 };
enum vm_wifi_state { VM_WIFI_UNAVAILABLE, VM_WIFI_IDLE, VM_WIFI_JOINING, VM_WIFI_ASSOCIATED };
#define VM_WIFI_SCAN_MAX 12u

struct vm_wifi_status {
    uint32_t state, address;
    int32_t rssi;
    char ssid[33];
    uint8_t reserved[3];
};
struct vm_wifi_ap {
    char ssid[33];
    uint8_t bssid[6];
    int8_t rssi;
    uint8_t channel, auth;
};
struct vm_wifi_scan { uint32_t count; struct vm_wifi_ap aps[VM_WIFI_SCAN_MAX]; };
struct vm_wifi_join { char ssid[33], passphrase[65]; };

_Static_assert(sizeof(struct vm_wifi_status) == 48, "Wi-Fi status ABI");
_Static_assert(sizeof(struct vm_wifi_ap) == 42, "Wi-Fi AP ABI");
_Static_assert(sizeof(struct vm_wifi_scan) == 508, "Wi-Fi scan ABI");
_Static_assert(sizeof(struct vm_wifi_join) == 98, "Wi-Fi join ABI");
#endif
