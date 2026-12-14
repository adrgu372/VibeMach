/*
 * VibeOS minimal DHCP client
 */

#ifndef DHCP_H
#define DHCP_H

#include <stdint.h>

// Run a full DHCP exchange (DISCOVER/OFFER/REQUEST/ACK).
// Blocking; pumps net_poll() internally. Returns 0 on success.
int dhcp_run(uint32_t timeout_ms);

// Called from net_poll(); renews the lease when it expires.
void dhcp_tick(void);

#endif
