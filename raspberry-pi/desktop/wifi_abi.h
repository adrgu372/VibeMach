#ifndef VIBE_WIFI_ABI_H
#define VIBE_WIFI_ABI_H
#include <stdint.h>
/* Proposed native WLAN control ABI. No QEMU backend: ENOSYS/ENODEV are
 * displayed as unavailable. Future Pi syscall dispatch must copy/validate
 * these bounded messages and run blocking hardware work outside scheduler lock. */
enum {VM_SYS_WIFI_STATUS=114, VM_SYS_WIFI_SCAN=115, VM_SYS_WIFI_CONNECT=116, VM_SYS_WIFI_DISCONNECT=117};
enum {VM_WIFI_UNAVAILABLE=0,VM_WIFI_IDLE=1,VM_WIFI_CONNECTING=2,VM_WIFI_CONNECTED=3};
#define VM_WIFI_SCAN_MAX 12u
struct vm_wifi_status {uint32_t state,address; int32_t rssi; char ssid[33]; uint8_t reserved[3];};
struct vm_wifi_ap {char ssid[33]; uint8_t bssid[6]; int8_t rssi; uint8_t channel,auth;};
struct vm_wifi_scan {uint32_t count; struct vm_wifi_ap aps[VM_WIFI_SCAN_MAX];};
struct vm_wifi_join {char ssid[33],passphrase[65];};
_Static_assert(sizeof(struct vm_wifi_status)==48,"wifi status ABI");
_Static_assert(sizeof(struct vm_wifi_ap)==42,"wifi AP ABI");
_Static_assert(sizeof(struct vm_wifi_scan)==508,"wifi scan ABI");
_Static_assert(sizeof(struct vm_wifi_join)==98,"wifi join ABI");
#endif
