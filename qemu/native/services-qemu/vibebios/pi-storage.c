/* SPDX-License-Identifier: GPL-3.0-only */
#include "pi-drivers.h"
#include "pi-sd.h"

const struct vb_pi_storage_ops vb_pi_storage={
    .h=VB_PI_HEADER(VB_PI_STORAGE,vb_pi_storage_ops),
    .init=pi_sd_init,
    .sectors=pi_sd_sectors,
    .read=pi_sd_read_sector,
    .write=pi_sd_write_sector,
    .flush=pi_sd_flush,
};
