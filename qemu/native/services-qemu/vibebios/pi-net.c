/* SPDX-License-Identifier: GPL-3.0-only */
#include "pi-drivers.h"
#include "cyw43.h"
#include "vm-pi-driver.h"
#include "vibe/libc.h"
#include "../fdt.h"
/* Keep firmware, board NVRAM and regulatory CLM together as a matched set.
 * They are linked read-only into the Pi kernel, not fetched via the FAT VFS.
 * Never skip CLM upload or country validation if initialization fails. */
extern const uint8_t pi_wifi_fw_start[], pi_wifi_fw_end[];
extern const uint8_t pi_wifi_nvram_start[], pi_wifi_nvram_end[];
extern const uint8_t pi_wifi_clm_start[], pi_wifi_clm_end[];
static int pi_wifi_blob(const char *path, uint8_t *output, unsigned capacity) {
    const uint8_t *start, *end;
    if (fdt_eq(path, "/boot/wifi/fw.bin")) {
        start=pi_wifi_fw_start; end=pi_wifi_fw_end;
    } else if (fdt_eq(path, "/boot/wifi/nvram.txt")) {
        start=pi_wifi_nvram_start; end=pi_wifi_nvram_end;
    } else if (fdt_eq(path, "/boot/wifi/clm.bin")) {
        start=pi_wifi_clm_start; end=pi_wifi_clm_end;
    } else return -2;
    uintptr_t length=(uintptr_t)end-(uintptr_t)start;
    if (!length || length>capacity) return -27;
    memcpy(output,start,length);
    return (int)length;
}

static int init(void){return cyw43_init(pi_wifi_blob);}
const struct vb_pi_net_ops vb_pi_net={
    .h=VB_PI_HEADER(VB_PI_NET,vb_pi_net_ops),
    .init=init,
    .shutdown=cyw43_shutdown,
    .service=cyw43_service,
    .available=cyw43_available,
    .link_state=cyw43_link_state,
    .set_board_mac=cyw43_set_board_mac,
    .get_mac=cyw43_get_mac,
    .send=cyw43_send,
    .receive=cyw43_receive,
    .scan=cyw43_scan,
    .connect=cyw43_connect,
    .status=cyw43_status,
    .disconnect=cyw43_disconnect,
};
