/*
 * VibeOS minimal DHCP client
 *
 * Blocking DISCOVER/OFFER/REQUEST/ACK exchange over the existing UDP API,
 * pumping net_poll() while waiting. Used by the WiFi driver after join.
 */

#include "dhcp.h"
#include "net.h"
#include "printf.h"
#include "string.h"
#include "irq.h"
#include "hal/hal.h"

static int in_dhcp;

static uint8_t dhcp_xid[4];
static uint8_t dhcp_mac[6];
static volatile int got_offer, got_ack, got_nak;
static uint32_t offered_ip, server_ip, opt_mask, opt_gw, opt_dns, opt_lease;

static uint32_t lease_expiry;   /* tick count when the lease expires */
static uint32_t lease_server;

static uint32_t be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | (p[1] << 16) | (p[2] << 8) | p[3];
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v;
}

static void dhcp_recv(uint32_t src_ip, uint16_t src_port, uint16_t dst_port,
                      const void *data, uint32_t len) {
    (void)src_port;
    (void)dst_port;
    const uint8_t *p = (const uint8_t *)data;
    if (len < 244 || p[0] != 2) return;
    if (memcmp(p + 4, dhcp_xid, 4) != 0) return;
    if (p[236] != 99 || p[237] != 130 || p[238] != 83 || p[239] != 99) return;

    uint32_t yiaddr = be32(p + 16);
    uint32_t srv = be32(p + 20);
    if (srv == 0) srv = src_ip;

    int type = 0;
    uint32_t mask = 0xffffff00, gw = 0, dns = 0, lease = 0;
    uint32_t i = 240;
    while (i < len) {
        uint8_t opt = p[i++];
        if (opt == 255) break;
        if (opt == 0) continue;
        if (i >= len) break;
        uint8_t ol = p[i++];
        if (i + ol > len) break;
        switch (opt) {
            case 53: if (ol >= 1) type = p[i]; break;
            case 54: if (ol >= 4) srv = be32(p + i); break;
            case 1:  if (ol >= 4) mask = be32(p + i); break;
            case 3:  if (ol >= 4) gw = be32(p + i); break;
            case 6:  if (ol >= 4) dns = be32(p + i); break;
            case 51: if (ol >= 4) lease = be32(p + i); break;
            default: break;
        }
        i += ol;
    }

    if (type == 2) {            /* OFFER */
        offered_ip = yiaddr;
        server_ip = srv;
        opt_mask = mask; opt_gw = gw; opt_dns = dns; opt_lease = lease;
        got_offer = 1;
    } else if (type == 5) {     /* ACK */
        if (yiaddr) offered_ip = yiaddr;
        server_ip = srv;
        if (mask) opt_mask = mask;
        if (gw) opt_gw = gw;
        if (dns) opt_dns = dns;
        if (lease) opt_lease = lease;
        got_ack = 1;
    } else if (type == 6) {     /* NAK */
        got_nak = 1;
        got_offer = 0;
    }
}

/* Build a DHCP message; returns total length */
static uint32_t dhcp_build(uint8_t *msg, int type, uint32_t ciaddr,
                           uint32_t req_ip, uint32_t srv, int broadcast) {
    memset(msg, 0, 320);
    msg[0] = 1;     /* BOOTREQUEST */
    msg[1] = 1;     /* Ethernet */
    msg[2] = 6;     /* hlen */
    memcpy(msg + 4, dhcp_xid, 4);
    if (broadcast) msg[10] = 0x80;  /* broadcast flag */
    put_be32(msg + 12, ciaddr);
    memcpy(msg + 28, dhcp_mac, 6);
    msg[236] = 99; msg[237] = 130; msg[238] = 83; msg[239] = 99;

    uint32_t i = 240;
    msg[i++] = 53; msg[i++] = 1; msg[i++] = type;
    if (req_ip) {
        msg[i++] = 50; msg[i++] = 4; put_be32(msg + i, req_ip); i += 4;
    }
    if (srv) {
        msg[i++] = 54; msg[i++] = 4; put_be32(msg + i, srv); i += 4;
    }
    msg[i++] = 55; msg[i++] = 4;
    msg[i++] = 1; msg[i++] = 3; msg[i++] = 6; msg[i++] = 15;
    msg[i++] = 255;
    return i;
}

static int dhcp_exchange(uint32_t timeout_ms, int renew) {
    if (in_dhcp) return -1;
    in_dhcp = 1;

    net_get_mac(dhcp_mac);
    uint32_t t = hal_get_time_us();
    dhcp_xid[0] = t; dhcp_xid[1] = t >> 8; dhcp_xid[2] = t >> 16; dhcp_xid[3] = t >> 24;
    if (renew) dhcp_xid[0] |= 1;

    got_offer = got_ack = got_nak = 0;
    offered_ip = server_ip = opt_gw = opt_dns = opt_lease = 0;
    opt_mask = 0xffffff00;

    uint8_t msg[320];
    udp_bind(68, dhcp_recv);

    uint32_t start = hal_get_time_us();
    uint32_t next_send = start;
    uint32_t backoff = 1000000;
    int request_sent = 0;
    int result = -1;

    if (renew) {
        /* Unicast REQUEST from our current address */
        uint32_t n = dhcp_build(msg, 3, net_get_ip(), 0, lease_server, 0);
        udp_send(lease_server, 68, 67, msg, n);
        request_sent = 1;
        next_send = start + 2000000;
    } else {
        /* Source must be 0.0.0.0 while discovering */
        net_set_config(0, 0, 0, 0);
        uint32_t n = dhcp_build(msg, 1, 0, 0, 0, 1);
        udp_send(0xffffffff, 68, 67, msg, n);
        next_send = start + 1000000;
    }

    while (hal_get_time_us() - start < timeout_ms * 1000) {
        net_poll();
        sleep_ms(10);
        uint32_t now = hal_get_time_us();

        if (got_ack) {
            if (offered_ip == 0) offered_ip = net_get_ip();
            net_set_config(offered_ip, opt_mask,
                           opt_gw ? opt_gw : offered_ip,
                           opt_dns ? opt_dns : opt_gw);
            if (opt_lease) {
                lease_expiry = (uint32_t)hal_timer_get_ticks() + opt_lease * 100;
                lease_server = server_ip;
            }
            printf("[DHCP] Lease: %s (gw %u.%u.%u.%u)\n", ip_to_str(offered_ip),
                   (opt_gw >> 24) & 0xFF, (opt_gw >> 16) & 0xFF,
                   (opt_gw >> 8) & 0xFF, opt_gw & 0xFF);
            result = 0;
            break;
        }

        if (got_nak) {
            got_nak = 0;
            got_offer = 0;
            request_sent = 0;
            if (renew) break;   /* fall back to full discovery next time */
            next_send = now;
        }

        if (got_offer && !request_sent) {
            uint32_t n = dhcp_build(msg, 3, 0, offered_ip, server_ip, 1);
            udp_send(0xffffffff, 68, 67, msg, n);
            request_sent = 1;
            next_send = now + 1000000;
            backoff = 1000000;
        }

        if (now >= next_send && !got_ack) {
            if (request_sent) {
                uint32_t n = dhcp_build(msg, 3, renew ? net_get_ip() : 0,
                                        renew ? 0 : offered_ip, server_ip, !renew);
                udp_send(renew ? lease_server : 0xffffffff, 68, 67, msg, n);
            } else {
                uint32_t n = dhcp_build(msg, 1, 0, 0, 0, 1);
                udp_send(0xffffffff, 68, 67, msg, n);
            }
            next_send = now + backoff;
            if (backoff < 4000000) backoff *= 2;
        }
    }

    udp_unbind(68);
    in_dhcp = 0;
    return result;
}

int dhcp_run(uint32_t timeout_ms) {
    return dhcp_exchange(timeout_ms, 0);
}

void dhcp_tick(void) {
    if (!lease_expiry || in_dhcp) return;
    if ((uint32_t)hal_timer_get_ticks() < lease_expiry) return;
    if (dhcp_exchange(5000, 1) < 0) {
        /* Retry in 30s; keep the old config meanwhile */
        lease_expiry = (uint32_t)hal_timer_get_ticks() + 3000;
    }
}
