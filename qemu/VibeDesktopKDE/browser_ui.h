/* SPDX-License-Identifier: GPL-3.0-only
 * Isolated VibeWeb desktop window over a shared framebuffer surface. */
#include "vibe/browser_window.h"
static struct vibe_browser_surface *browser_surface;
static long browser_child = -1;
static unsigned browser_seq_seen;
static int browser_closing;
static int browser_button_down;
static int browser_starting;
static int browser_pending_start;
static unsigned browser_init_page;

static int browser_client(int x, int y, window_t *w)
{
    return inside(x, y, w->x + 1, w->y + TITLE_BAR_HEIGHT + 1, w->w - 2, w->h - TITLE_BAR_HEIGHT - 3);
}

static void browser_send(uint16_t type, uint16_t code, int32_t value)
{
    if (!browser_surface) return;
    uint32_t head = __atomic_load_n(&browser_surface->input_head, __ATOMIC_RELAXED);
    uint32_t tail = __atomic_load_n(&browser_surface->input_tail, __ATOMIC_ACQUIRE);
    if (head - tail >= VIBE_BROWSER_EVENTS) return;
    struct vibe_browser_event *ev = &browser_surface->events[head % VIBE_BROWSER_EVENTS];
    ev->type = type; ev->code = code; ev->value = value;
    __atomic_store_n(&browser_surface->input_head, head + 1u, __ATOMIC_RELEASE);
}

static void browser_abs(int gx, int gy, window_t *w)
{
    int cw = w->w - 2, ch = w->h - TITLE_BAR_HEIGHT - 3;
    if (cw < 1 || ch < 1) return;
    int bx = clamp((gx - w->x - 1) * (int)VIBE_BROWSER_W / cw, 0, (int)VIBE_BROWSER_W - 1);
    int by = clamp((gy - w->y - TITLE_BAR_HEIGHT - 1) * (int)VIBE_BROWSER_H / ch, 0, (int)VIBE_BROWSER_H - 1);
    browser_send(VM_EV_ABS, 0, (int32_t)((uint32_t)bx * 32767u / (VIBE_BROWSER_W - 1u)));
    browser_send(VM_EV_ABS, 1, (int32_t)((uint32_t)by * 32767u / (VIBE_BROWSER_H - 1u)));
}

static void browser_hover(int x, int y)
{
    if (!browser_surface || !windows[BROWSER].active || windows[BROWSER].minimized) return;
    if (focused_window != BROWSER || dialog || menu_open || ctx_count || tray_open) return;
    if (drag >= 0 || resize >= 0 || selecting) return;
    if (!browser_client(x, y, &windows[BROWSER])) return;
    browser_abs(x, y, &windows[BROWSER]);
}

static void browser_mouse_down(window_t *w)
{
    if (!browser_surface) return;
    browser_abs(mx, my, w);
    browser_send(VM_EV_KEY, 272, 1);
    browser_button_down = 1;
}

static void browser_mouse_up(void)
{
    if (browser_button_down) {
        browser_send(VM_EV_KEY, 272, 0);
        browser_button_down = 0;
    }
}

static void browser_key(unsigned code, int value)
{
    if (browser_surface && windows[BROWSER].active && !windows[BROWSER].minimized)
        browser_send(VM_EV_KEY, (uint16_t)code, value);
}

static void browser_scroll(int value)
{
    if (browser_surface) browser_send(VM_EV_REL, 8, value);
}

static void browser_start(void)
{
    if (browser_child >= 0) return;
    if (!browser_surface) {
        browser_surface = vibe_map_any(VIBE_BROWSER_BYTES);
        if (!browser_surface) { notify("Cannot allocate VibeWeb surface"); return; }
        memset(browser_surface, 0, 4096);
        browser_surface->version = VIBE_BROWSER_VERSION;
        browser_surface->width = VIBE_BROWSER_W;
        browser_surface->height = VIBE_BROWSER_H;
        browser_surface->stride = VIBE_BROWSER_W;
    }
    browser_surface->closing = 0; browser_surface->seq = 0; browser_surface->busy = 0;
    browser_surface->state = VBS_START; browser_surface->input_head = browser_surface->input_tail = 0;
    browser_seq_seen = 0; browser_button_down = 0; browser_closing = 0; browser_starting = 0;
    const char *page = "/disk/start.html";
    struct vm_stat st;
    if (vibe_stat(page, &st) || (st.mode & 0170000u) != 0100000u) page = "https://example.com/";
    char *args[] = {"/disk/vibeweb", "--window", (char *)page, 0};
    long h = vibe_spawn_suspended(args[0], args, 0);
    if (h >= 0) {
        browser_child = h; browser_starting = 1; browser_init_page = 1;
        return;
    }
    vibe_unmap(browser_surface, VIBE_BROWSER_BYTES);
    browser_surface = 0;
    notify("Cannot launch VibeWeb");
}

static void browser_request_start(void)
{
    if (browser_child >= 0 || browser_pending_start) return;
    browser_pending_start = 1;
}

static void browser_stop(void)
{
    browser_pending_start = 0;
    if (browser_starting && browser_child >= 0) {
        desktop_native(VM_SYS_KILL_CHILD, (uint64_t)browser_child, 0, 0);
        vibe_wait(browser_child);
        browser_child = -1; browser_starting = 0;
        if (browser_surface) { vibe_unmap(browser_surface, VIBE_BROWSER_BYTES); browser_surface = 0; }
        return;
    }
    if (browser_child >= 0) browser_closing = 1;
    if (browser_surface) __atomic_store_n(&browser_surface->closing, 1u, __ATOMIC_RELEASE);
}

static void browser_poll(void)
{
    if (browser_pending_start) {
        if (nonempty(damage)) return;
        browser_pending_start = 0;
        browser_start();
        return;
    }
    if (browser_child < 0) return;
    if (browser_starting && browser_surface) {
        unsigned total = VIBE_BROWSER_BYTES / 4096u, end = browser_init_page + 64u;
        if (end > total) end = total;
        volatile unsigned char *base = (volatile unsigned char *)browser_surface;
        for (unsigned pg = browser_init_page; pg < end; pg++) base[(size_t)pg * 4096u] = 0;
        browser_init_page = end;
        if (browser_init_page < total) return;
        struct vm_share s = {(uintptr_t)browser_surface, VIBE_BROWSER_VA, VIBE_BROWSER_BYTES, VM_PROT_READ | VM_PROT_WRITE, 0};
        if (!vibe_share_child(browser_child, &s) && !vibe_child_control(browser_child, VM_CHILD_RESUME)) {
            browser_starting = 0;
            vibe_printf("[DESKTOP] VibeWeb window launched\n");
            return;
        }
        desktop_native(VM_SYS_KILL_CHILD, (uint64_t)browser_child, 0, 0);
        vibe_wait(browser_child);
        browser_child = -1; browser_starting = 0;
        vibe_unmap(browser_surface, VIBE_BROWSER_BYTES); browser_surface = 0;
        notify("Cannot launch VibeWeb");
        if (windows[BROWSER].active) close_window(BROWSER);
        return;
    }
    long r = desktop_native(VM_SYS_WAIT_NOHANG, (uint64_t)browser_child, 0, 0);
    if (r == -11) {
        if (browser_surface && !browser_closing &&
            !__atomic_load_n(&browser_surface->busy, __ATOMIC_ACQUIRE)) {
            unsigned seq = __atomic_load_n(&browser_surface->seq, __ATOMIC_ACQUIRE);
            if (seq != browser_seq_seen) {
                browser_seq_seen = seq;
                if (windows[BROWSER].active && !windows[BROWSER].minimized) window_damage(BROWSER);
            }
        }
        return;
    }
    int closing = browser_closing;
    browser_child = -1;
    if (browser_surface) { vibe_unmap(browser_surface, VIBE_BROWSER_BYTES); browser_surface = 0; }
    browser_seq_seen = 0; browser_button_down = 0; browser_closing = 0;
    vibe_printf("[DESKTOP] VibeWeb window closed status=%ld\n", r);
    if (windows[BROWSER].active) {
        if (closing) browser_start();
        else { close_window(BROWSER); notify("VibeWeb closed"); }
    }
}

static void browser_shutdown(void)
{
    browser_pending_start = 0;
    if (browser_surface) __atomic_store_n(&browser_surface->closing, 1u, __ATOMIC_RELEASE);
    if (browser_child >= 0) {
        int exited = 0;
        if (!browser_starting) {
            for (unsigned t = 0; t < 100; t++) {
                if (desktop_native(VM_SYS_WAIT_NOHANG, (uint64_t)browser_child, 0, 0) != -11) { exited = 1; break; }
                vibe_nanosleep(10000000);
            }
        }
        if (!exited) {
            desktop_native(VM_SYS_KILL_CHILD, (uint64_t)browser_child, 0, 0);
            vibe_wait(browser_child);
        }
        browser_child = -1;
    }
    browser_starting = 0;
    if (browser_surface) { vibe_unmap(browser_surface, VIBE_BROWSER_BYTES); browser_surface = 0; }
    browser_seq_seen = 0; browser_button_down = 0; browser_closing = 0;
}

static void draw_browser(window_t *w)
{
    int x = w->x + 1, y = w->y + TITLE_BAR_HEIGHT + 1;
    int cw = w->w - 2, ch = w->h - TITLE_BAR_HEIGHT - 3;
    if (cw <= 0 || ch <= 0) return;
    damage_t r = intersect(clip, (damage_t){x, y, x + cw, y + ch});
    if (!nonempty(r)) return;
    if (!browser_surface || !browser_seq_seen) {
        rect(x, y, cw, ch, C(0xffffff));
        text(x + 16, y + 16, (browser_pending_start || browser_starting) ? "Starting VibeWeb..." : browser_child >= 0 ? "Loading VibeWeb..." : "VibeWeb is not running", INK, 0);
        return;
    }
    const uint32_t *src = browser_surface->pixels;
    if (cw == (int)VIBE_BROWSER_W && ch == (int)VIBE_BROWSER_H) {
        for (int yy = r.y0; yy < r.y1; yy++) {
            uint32_t *dst = pixels + (yy - tile_y) * tile_stride + (r.x0 - tile_x);
            const uint32_t *row = src + (size_t)(yy - y) * VIBE_BROWSER_W + (r.x0 - x);
            memcpy(dst, row, (size_t)(r.x1 - r.x0) * sizeof(uint32_t));
        }
    } else {
        for (int yy = r.y0; yy < r.y1; yy++) {
            int sy = clamp(((yy - y) * (int)VIBE_BROWSER_H) / ch, 0, (int)VIBE_BROWSER_H - 1);
            const uint32_t *row = src + (size_t)sy * VIBE_BROWSER_W;
            uint32_t *dst = pixels + (yy - tile_y) * tile_stride + (r.x0 - tile_x);
            for (int xx = r.x0; xx < r.x1; xx++) {
                int sx = clamp(((xx - x) * (int)VIBE_BROWSER_W) / cw, 0, (int)VIBE_BROWSER_W - 1);
                dst[xx - r.x0] = row[sx];
            }
        }
    }
}
