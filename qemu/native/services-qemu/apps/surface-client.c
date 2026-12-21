#include "vibe/libc.h"
#include "vibe/ui.h"
#include "vibe/window.h"

static void draw_surface(struct vui_surface *surface, unsigned slot) {
    static const uint32_t title[] = {0xff284f7a, 0xff3d6c93};
    static const uint32_t background[] = {0xffeef3f8, 0xfff5f6f7};
    vui_fill(surface, (struct vui_rect){0, 0, VIBE_WINDOW_WIDTH, VIBE_WINDOW_HEIGHT},
             background[slot]);
    vui_fill(surface, (struct vui_rect){0, 0, VIBE_WINDOW_WIDTH, 12}, title[slot]);
    for (int i = 0; i < 3; i++) {
        vui_fill(surface, (struct vui_rect){8, 20 + i * 10, 100 - i * 15, 4}, 0xffa4b9cd);
    }
    vui_fill(surface, (struct vui_rect){112, 3, 7, 6}, 0xfff0a070);
}

int main(int argc, char **argv, char **envp) {
    (void)envp;
    if (argc != 2 || strcmp(argv[1], "windowserver")) return 1;
    struct vibe_window_surface *shared = (struct vibe_window_surface *)(uintptr_t)VIBE_WINDOW_CLIENT_VA;
    if (shared->version != VIBE_WINDOW_VERSION || shared->slot > 1 || !shared->notice || vibe_restrict(0))
        return 2;
    struct vui_surface surface = {shared->pixels, VIBE_WINDOW_WIDTH, VIBE_WINDOW_HEIGHT, VIBE_WINDOW_WIDTH};
    draw_surface(&surface, shared->slot);
    __atomic_store_n(&shared->submitted, 1u, __ATOMIC_RELEASE);
    if (vibe_port_send((long)shared->notice, VIBE_WINDOW_READY)) return 3;
    while (!__atomic_load_n(&shared->closing, __ATOMIC_ACQUIRE)) {
        if (vibe_port_dead_name() == (long)shared->notice) return 0;
        vibe_nanosleep(20000000);
    }
    return 0;
}
