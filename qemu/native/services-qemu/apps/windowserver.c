#include "vibe/libc.h"
#include "vibe/ui.h"
#include "vibe/window.h"
#include "desktop-settings.h"

#define CLIENTS 2u
#define TILE_ROWS 24u

struct client {
    struct vibe_window_surface *shared;
    struct vui_surface surface;
    long task, port;
};

static void check(int ok, unsigned step) {
    if (ok) return;
    vibe_printf("[WINDOWSERVER] FAIL step %u errno %d\n", step, vibe_errno);
    vibe_exit(1);
}

static void launch_client(struct client *client, unsigned slot) {
    struct vibe_window_surface *page = vibe_map_any(sizeof(*page));
    check(page != 0, 4);
    /* The shared-memory syscall requires resident source frames. */
    memset(page, 0, sizeof(*page));
    long port = vibe_port_create();
    check(port > 0, 5);
    char *args[] = {(char *)"/bin/surface-client", (char *)"windowserver", 0};
    long task = vibe_spawn_suspended(args[0], args, 0);
    check(task > 0, 6);
    long send = vibe_port_copy_send(port, task);
    check(send > 0, 7);
    *client = (struct client){
        .shared = page,
        .surface = {page->pixels, VIBE_WINDOW_WIDTH, VIBE_WINDOW_HEIGHT, VIBE_WINDOW_WIDTH},
        .task = task,
        .port = port
    };
    page->version = VIBE_WINDOW_VERSION;
    page->notice = (uint64_t)send;
    page->slot = slot;
    struct vm_share sh = {(uintptr_t)page, VIBE_WINDOW_CLIENT_VA, sizeof(*page),
                          VM_PROT_READ | VM_PROT_WRITE, 0};
    check(!vibe_share_child(task, &sh), 8);
}

static void paint(const struct vm_display_info *display, struct vui_surface *tile,
                  const struct client clients[CLIENTS], const struct vui_wm *wm,
                  int pointer_x, int pointer_y, unsigned rows,
                  const struct desktop_settings *settings, unsigned notify) {
    int light = settings->theme == DESKTOP_LIGHT, romanian = settings->language == DESKTOP_RO;
    uint32_t panel = light ? 0xffedf2f7 : 0xff182638;
    uint32_t accent = light ? 0xff496da1 : 0xff4c80ba;
    uint32_t label = light ? 0xff20344e : 0xffedf5ff;
    for (unsigned y = 0; y < display->height; y += rows) {
        unsigned n = display->height - y;
        if (n > rows) n = rows;
        tile->height = n;
        for (unsigned row = 0; row < n; row++) {
            unsigned position = y + row;
            unsigned blue = 63 + position / 4;
            if (blue > 255) blue = 255;
            uint32_t color = 0xff000000u | ((15 + position / 6) << 16) |
                             ((31 + position / 6) << 8) | blue;
            if (settings->wallpaper == DESKTOP_SOLID) color = light ? 0xffd0dbec : 0xff1d2b45;
            else if (light) {
                unsigned step = position / 24;
                color = 0xff000000u | ((205 - step) << 16) | ((219 - step) << 8) | (241 - step);
            }
            vui_fill(tile, (struct vui_rect){0, (int)row, (int)display->width, 1}, color);
        }
        vui_fill(tile, (struct vui_rect){0, -(int)y, (int)display->width, 25}, panel);
        vui_fill(tile, (struct vui_rect){12, 6 - (int)y, 65, 13}, accent);
        vui_text(tile, 92, 4 - (int)y, romanian ? "Aplicații" : "Applications", label);
        for (unsigned i = 0; i < wm->count; i++) {
            const struct vui_window *window = &wm->windows[i];
            int x = window->rect.x, window_y = window->rect.y - (int)y;
            vui_fill(tile, (struct vui_rect){x + 4, window_y + 5, window->rect.w, window->rect.h},
                     0xff172335);
            vui_blend(tile, &clients[window->id - 1].surface, x, window_y, 255);
        }
        int dock = (int)display->height - (int)y;
        int center = (int)display->width / 2;
        vui_fill(tile, (struct vui_rect){center - 85, dock - 44, 170, 34}, 0xff263e59);
        for (int i = 0; i < 5; i++)
            vui_fill(tile, (struct vui_rect){center - 73 + i * 30, dock - 38, 22, 22},
                     0xff79a3d8 - (uint32_t)(i * 0x00090903));
        if (notify) {
            int left = (int)display->width - 164;
            vui_fill(tile, (struct vui_rect){left, 32 - (int)y, 154, 28}, panel);
            vui_text(tile, left + 8, 39 - (int)y,
                     romanian ? "Preferințe salvate" : "Settings saved", label);
        }
        vui_fill(tile, (struct vui_rect){pointer_x, pointer_y - (int)y, 3, 13}, 0xffffffff);
        vui_fill(tile, (struct vui_rect){pointer_x, pointer_y - (int)y, 10, 3}, 0xffffffff);
        struct vm_display_blit rect = {0, y, display->width, n, tile->stride * 4, 0,
                                       (uintptr_t)tile->pixels};
        check(!vibe_display_blit(&rect), 11);
    }
    for (unsigned tries = 0; tries < 300; tries++) {
        if (!vibe_display_present()) return;
        check(vibe_errno == 11, 12);
        vibe_nanosleep(10000000);
    }
    check(0, 13);
}

static int clamp_pointer(int previous, int delta, unsigned limit) {
    int64_t value = (int64_t)previous + delta;
    if (value < 0) return 0;
    if (value >= limit) return (int)limit - 1;
    return (int)value;
}

int main(int argc, char **argv, char **envp) {
    (void)envp;
    int once = argc > 1 && !strcmp(argv[1], "--once");
    struct vm_display_info display;
    check(!vibe_display_open(&display) && display.width >= 320 && display.width <= 1920 &&
          display.height >= 240 && display.height <= 1080 && display.format == VM_PIX_XRGB8888, 1);
    struct vm_input_info input;
    check(!vibe_input_info(&input), 2);
    struct desktop_settings settings;
    if (desktop_settings_load(&settings)) vibe_printf("[DESKTOP] loaded default preferences\n");

    struct client clients[CLIENTS];
    for (unsigned slot = 0; slot < CLIENTS; slot++) launch_client(&clients[slot], slot);
    for (unsigned slot = 0; slot < CLIENTS; slot++)
        check(!vibe_child_control(clients[slot].task, VM_CHILD_RESUME), 9);
    for (unsigned slot = 0; slot < CLIENTS; slot++) {
        uint64_t notice;
        check(!vibe_port_receive(clients[slot].port, &notice, 300) && notice == VIBE_WINDOW_READY &&
              __atomic_load_n(&clients[slot].shared->submitted, __ATOMIC_ACQUIRE) == 1, 10);
    }
    check(clients[0].surface.pixels[0] == 0xff284f7a &&
          clients[1].surface.pixels[0] == 0xff3d6c93, 14);
    vibe_printf("[WINDOWSERVER] PASS two isolated clients published through private Mach ports\n");

    unsigned rows = 65536u / (display.width * 4u);
    if (rows > TILE_ROWS) rows = TILE_ROWS;
    uint32_t *pixels = vibe_malloc(display.width * rows * 4u);
    check(pixels != 0, 15);
    struct vui_surface tile = {pixels, display.width, rows, display.width};
    struct vui_wm wm = {0};
    check(!vui_wm_add(&wm, 1, (struct vui_rect){120, 85, VIBE_WINDOW_WIDTH, VIBE_WINDOW_HEIGHT}) &&
          !vui_wm_add(&wm, 2, (struct vui_rect){205, 120, VIBE_WINDOW_WIDTH, VIBE_WINDOW_HEIGHT}), 16);
    int x = (int)display.width / 2, y = (int)display.height / 2;
    int drag = 0, anchor_x = 0, anchor_y = 0;
    paint(&display, &tile, clients, &wm, x, y, rows, &settings, 0);
    vibe_printf("[DESKTOP] language=%s theme=%s wallpaper=%s\n", desktop_languages[settings.language],
                desktop_themes[settings.theme], desktop_wallpapers[settings.wallpaper]);
    vibe_printf("[DESKTOP] PASS shared client surface, userspace compositor and display present; input devices=%u\n",
                input.devices);
    if (!once) {
        vibe_printf("%s\n", settings.language == DESKTOP_RO ?
            "VibeWindowServer: trage ferestrele cu mouse-ul. Escape închide." :
            "VibeWindowServer: move the mouse to drag windows. Escape exits.");
    }
    unsigned refresh = 0, notification = 0;
    while (!once) {
        struct vm_input_event event;
        int dirty = 0, quit = 0;
        while (!vibe_input_read(&event)) {
            if (event.type == VM_EV_KEY && event.code == 1 && event.value == 1) {
                quit = 1;
                break;
            }
            if (event.type == VM_EV_REL && event.code == 0) {
                x = clamp_pointer(x, event.value, display.width);
                dirty = 1;
            }
            if (event.type == VM_EV_REL && event.code == 1) {
                y = clamp_pointer(y, event.value, display.height);
                dirty = 1;
            }
            if (event.type == VM_EV_KEY && event.code == 272) {
                drag = event.value ? (int)vui_wm_hit(&wm, x, y) : 0;
                if (drag) {
                    vui_wm_focus(&wm, (uint32_t)drag);
                    struct vui_rect current = wm.windows[wm.count - 1].rect;
                    anchor_x = x - current.x;
                    anchor_y = y - current.y;
                    dirty = 1;
                }
            }
            if (drag && dirty) vui_wm_move(&wm, (uint32_t)drag, x - anchor_x, y - anchor_y);
        }
        if (quit) break;
        if (notification && !--notification) dirty = 1;
        if (++refresh == 50) {
            struct desktop_settings latest;
            refresh = 0;
            if (!desktop_settings_load(&latest) &&
                (latest.language != settings.language || latest.theme != settings.theme ||
                 latest.wallpaper != settings.wallpaper)) {
                settings = latest;
                notification = 100;
                dirty = 1;
            }
        }
        if (dirty) paint(&display, &tile, clients, &wm, x, y, rows, &settings, notification);
        vibe_nanosleep(20000000);
    }
    for (unsigned slot = 0; slot < CLIENTS; slot++)
        __atomic_store_n(&clients[slot].shared->closing, 1u, __ATOMIC_RELEASE);
    for (unsigned slot = 0; slot < CLIENTS; slot++) {
        check(vibe_wait(clients[slot].task) == 0 && !vibe_port_destroy(clients[slot].port) &&
              !vibe_unmap(clients[slot].shared, sizeof(*clients[slot].shared)), 17);
    }
    vibe_free(pixels);
    check(!vibe_display_close(), 18);
    vibe_printf("[WINDOWSERVER] PASS clients reaped and display released\n");
    return 0;
}
