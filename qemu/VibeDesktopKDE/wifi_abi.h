#ifndef VIBE_WIFI_ABI_H
#define VIBE_WIFI_ABI_H
/* Compatibility names for the desktop; wire declarations from the shared kernel. */
#include "abi/wifi_calls.h"
#define VM_SYS_WIFI_CONNECT VM_SYS_WIFI_JOIN
#define VM_SYS_WIFI_DISCONNECT VM_SYS_WIFI_LEAVE
#define VM_WIFI_CONNECTING VM_WIFI_JOINING
#define VM_WIFI_CONNECTED VM_WIFI_ASSOCIATED
#endif
