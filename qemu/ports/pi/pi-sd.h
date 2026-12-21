#ifndef VIBEMACH_PI_SD_H
#define VIBEMACH_PI_SD_H

#include <stdint.h>

int pi_sd_init(void);
uint64_t pi_sd_sectors(void);
int pi_sd_read_sector(void *context, uint64_t sector, unsigned char *out);

int pi_sd_write_sector(void *context, uint64_t sector, const unsigned char *in);
int pi_sd_flush(void *context);

#endif
