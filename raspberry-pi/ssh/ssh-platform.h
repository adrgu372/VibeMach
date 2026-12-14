#ifndef SSH_PI_PLATFORM
#define SSH_PI_PLATFORM
#include <stddef.h>
#include <stdint.h>
#include "string.h"
#include "platform.h"
#include "net.h"
#include "cyw43.h"
int ssh_random(void *,unsigned);
void ssh_yield(void);
void ssh_log(const char *);
int ssh_readfile(const char *,uint8_t *,unsigned);
int vibe_snprintf(char *,size_t,const char *,...);
#endif
