/*
 * SDIO transport over the Arasan SDHCI controller (Pi Zero 2W WiFi).
 * Only usable when the SD card runs on SDHOST (see sdhost.c).
 */

#ifndef SDIO_ARASAN_H
#define SDIO_ARASAN_H

#include <stdint.h>

#define SDIO_FN_BUS       0   /* CCCR */
#define SDIO_FN_BACKPLANE 1   /* backplane window */
#define SDIO_FN_WLAN      2   /* data frames */

#define SDIO_BLOCK_SIZE   64  /* F1/F2 block size used by this driver */

int sdio_arasan_init(void);
void sdio_arasan_shutdown(void);

int sdio_arasan_set_clock(uint32_t hz);

/* CMD52 single-byte register access; read returns value or -1 */
int sdio_cmd52_read(uint32_t fn, uint32_t addr);
int sdio_cmd52_write(uint32_t fn, uint32_t addr, uint8_t val);

/*
 * CMD53 multi-byte transfer.
 * block_mode=0: byte mode, len <= 512, addr fixed/increment per op.
 * block_mode=1: len must be a multiple of SDIO_BLOCK_SIZE.
 * Large transfers are split internally. increment=1 advances the address.
 */
int sdio_cmd53_read(uint32_t fn, uint32_t addr, void *buf, uint32_t len,
                    int block_mode, int increment);
int sdio_cmd53_write(uint32_t fn, uint32_t addr, const void *buf, uint32_t len,
                     int block_mode, int increment);

#endif
