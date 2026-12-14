/*
 * VibeOS wifi command (Raspberry Pi Zero 2W)
 *
 * Usage: wifi scan
 *        wifi connect <ssid> [password]
 *        wifi status
 *        wifi disconnect
 *        wifi auto          (connect using /etc/wifi.conf)
 */

#include "../lib/vibe.h"

static kapi_t *k;

static void out_puts(const char *s) {
    if (k->stdio_puts) k->stdio_puts(s);
    else k->puts(s);
}

static void out_putc(char c) {
    if (k->stdio_putc) k->stdio_putc(c);
    else k->putc(c);
}

static void out_num(int n) {
    if (n < 0) {
        out_putc('-');
        n = -n;
    }
    if (n == 0) {
        out_putc('0');
        return;
    }
    char buf[12];
    int i = 0;
    while (n > 0) {
        buf[i++] = '0' + (n % 10);
        n /= 10;
    }
    while (i > 0) {
        out_putc(buf[--i]);
    }
}

static void print_ip(uint32_t ip) {
    out_num((ip >> 24) & 0xff);
    out_putc('.');
    out_num((ip >> 16) & 0xff);
    out_putc('.');
    out_num((ip >> 8) & 0xff);
    out_putc('.');
    out_num(ip & 0xff);
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b) {
        if (*a != *b) return 0;
        a++; b++;
    }
    return *a == *b;
}

static void show_status(void) {
    wifi_status_t st;
    if (k->wifi_status(&st) < 0) {
        out_puts("WiFi unavailable\n");
        return;
    }
    out_puts("State: ");
    switch (st.state) {
        case 0: out_puts("unavailable"); break;
        case 1: out_puts("disconnected"); break;
        case 2: out_puts("connecting"); break;
        case 3: out_puts("connected"); break;
        default: out_puts("unknown"); break;
    }
    out_putc('\n');
    if (st.state == 3) {
        out_puts("SSID:  ");
        out_puts(st.ssid);
        out_putc('\n');
        out_puts("RSSI:  ");
        out_num(st.rssi);
        out_puts(" dBm\n");
        out_puts("IP:    ");
        print_ip(st.ip);
        out_putc('\n');
    }
}

static void do_scan(void) {
    wifi_scan_result_t results[16];
    out_puts("Scanning...\n");
    int n = k->wifi_scan(results, 16);
    if (n < 0) {
        out_puts("Scan failed (WiFi unavailable?)\n");
        return;
    }
    out_puts("SSID                             CH   RSSI  AUTH\n");
    for (int i = 0; i < n; i++) {
        wifi_scan_result_t *r = &results[i];
        int len = 0;
        while (r->ssid[len] && len < 32) len++;
        if (len == 0) {
            out_puts("<hidden>");
            len = 8;
        } else {
            out_puts(r->ssid);
        }
        for (int s = len; s < 33; s++) out_putc(' ');
        out_num(r->channel);
        if (r->channel < 10) out_putc(' ');
        out_puts("   ");
        out_num(r->rssi);
        out_puts("  ");
        switch (r->auth) {
            case 0: out_puts("OPEN"); break;
            case 1: out_puts("WEP"); break;
            case 2: out_puts("WPA"); break;
            case 3: out_puts("WPA2"); break;
            default: out_puts("?"); break;
        }
        out_putc('\n');
    }
    out_num(n);
    out_puts(" networks found\n");
}

static int do_connect(const char *ssid, const char *pass) {
    out_puts("Connecting to ");
    out_puts(ssid);
    out_puts("...\n");
    if (k->wifi_connect(ssid, pass) < 0) {
        out_puts("Connection failed\n");
        return 1;
    }
    out_puts("Connected!\n");
    show_status();
    return 0;
}

static int do_auto(void) {
    void *f = k->open("/etc/wifi.conf");
    if (!f) {
        out_puts("wifi auto: /etc/wifi.conf not found\n");
        return 1;
    }
    char buf[512];
    int len = k->read(f, buf, sizeof(buf) - 1, 0);
    k->close(f);
    if (len <= 0) {
        out_puts("wifi auto: empty /etc/wifi.conf\n");
        return 1;
    }
    buf[len] = '\0';

    char ssid[33] = {0};
    char pass[65] = {0};

    char *line = buf;
    while (line && *line) {
        char *next = line;
        while (*next && *next != '\n') next++;
        if (*next) *next++ = '\0';
        /* strip CR */
        char *end = line;
        while (*end) end++;
        while (end > line && (end[-1] == '\r' || end[-1] == ' ')) *--end = '\0';

        if (line[0] != '#' && line[0] != '\0') {
            char *eq = line;
            while (*eq && *eq != '=') eq++;
            if (*eq) {
                *eq = '\0';
                char *val = eq + 1;
                if (str_eq(line, "ssid")) {
                    int i = 0;
                    while (val[i] && i < 32) { ssid[i] = val[i]; i++; }
                    ssid[i] = '\0';
                } else if (str_eq(line, "pass")) {
                    int i = 0;
                    while (val[i] && i < 64) { pass[i] = val[i]; i++; }
                    pass[i] = '\0';
                }
            }
        }
        line = next;
    }

    if (!ssid[0]) {
        out_puts("wifi auto: no ssid= in /etc/wifi.conf\n");
        return 1;
    }
    return do_connect(ssid, pass[0] ? pass : 0);
}

int main(kapi_t *kapi, int argc, char **argv) {
    k = kapi;

    if (!k->wifi_available || !k->wifi_available()) {
        out_puts("WiFi unavailable (QEMU or driver init failed)\n");
        return 1;
    }

    if (argc < 2 || str_eq(argv[1], "status")) {
        show_status();
        return 0;
    }
    if (str_eq(argv[1], "scan")) {
        do_scan();
        return 0;
    }
    if (str_eq(argv[1], "connect")) {
        if (argc < 3) {
            out_puts("Usage: wifi connect <ssid> [password]\n");
            return 1;
        }
        return do_connect(argv[2], argc > 3 ? argv[3] : 0);
    }
    if (str_eq(argv[1], "disconnect")) {
        k->wifi_disconnect();
        out_puts("Disconnected\n");
        return 0;
    }
    if (str_eq(argv[1], "auto")) {
        return do_auto();
    }

    out_puts("Usage: wifi scan | connect <ssid> [pass] | status | disconnect | auto\n");
    return 1;
}
