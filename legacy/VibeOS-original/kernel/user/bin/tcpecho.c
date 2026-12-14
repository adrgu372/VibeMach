/* Explicitly started, unauthenticated LAN diagnostic; not an SSH service. */
#include "../lib/vibe.h"

int main(kapi_t *k, int argc, char **argv) {
    (void)argc; (void)argv;
    if (!k->net_get_ip()) {
        vibe_puts(k, "Connect WiFi first.\n");
        return 1;
    }
    int listener = k->tcp_listen(2222);
    if (listener < 0) {
        vibe_puts(k, "Cannot listen on TCP 2222.\n");
        return 1;
    }
    vibe_puts(k, "TCP echo on port 2222. Press q locally to stop.\n");
    int client = -1, pending = 0, offset = 0;
    unsigned char buf[512];
    for (;;) {
        int key = vibe_getc(k);
        if (key == 'q' || key == 'Q' || key == 3 || !k->net_get_ip()) break;
        if (client < 0) {
            client = k->tcp_accept(listener);
            if (client >= 0) vibe_puts(k, "Client connected.\n");
        } else {
            if (!pending) {
                int n = k->tcp_recv(client, buf, sizeof(buf));
                if (n < 0) {
                    k->tcp_close(client); client = -1;
                    vibe_puts(k, "Client disconnected.\n");
                } else { pending = n; offset = 0; }
            }
            if (client >= 0 && pending) {
                int n = k->tcp_send(client, buf + offset, (uint32_t)pending);
                if (n <= 0) {
                    k->tcp_close(client); client = -1; pending = 0;
                    vibe_puts(k, "Send failed; client closed.\n");
                } else { offset += n; pending -= n; }
            }
        }
        k->yield();
    }
    if (client >= 0) k->tcp_close(client);
    k->tcp_close(listener);
    vibe_puts(k, "TCP echo stopped.\n");
    return 0;
}
