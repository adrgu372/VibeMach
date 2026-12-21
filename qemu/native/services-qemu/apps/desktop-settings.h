#ifndef VIBE_DESKTOP_SETTINGS_H
#define VIBE_DESKTOP_SETTINGS_H

#include "vibe/libc.h"

#define DESKTOP_SETTINGS_DISK "/disk/desktop.cfg"
#define DESKTOP_SETTINGS_BOOT "/boot/desktop.cfg"
#define DESKTOP_SETTINGS_BYTES 80u

enum desktop_language { DESKTOP_EN, DESKTOP_RO };
enum desktop_theme { DESKTOP_DARK, DESKTOP_LIGHT };
enum desktop_wallpaper { DESKTOP_GRADIENT, DESKTOP_SOLID };
struct desktop_settings { unsigned language, theme, wallpaper; };

static const char *const desktop_languages[] = {"en", "ro", 0};
static const char *const desktop_themes[] = {"dark", "light", 0};
static const char *const desktop_wallpapers[] = {"gradient", "solid", 0};

static int desktop_choice(const char *text, const char *const *choices) {
    for (unsigned i = 0; choices[i]; i++) if (!strcmp(text, choices[i])) return (int)i;
    return -1;
}

static int desktop_read(const char *path, char text[DESKTOP_SETTINGS_BYTES]) {
    long fd = vibe_open(path, VM_O_READ);
    if (fd < 0) return -vibe_errno;
    unsigned total = 0;
    int result = 0;
    for (;;) {
        long length = vibe_read((unsigned)fd, text + total, DESKTOP_SETTINGS_BYTES - total);
        if (length < 0) { result = -vibe_errno; break; }
        if (!length) break;
        total += (unsigned)length;
        if (total == DESKTOP_SETTINGS_BYTES) { result = -74; break; }
    }
    vibe_close((unsigned)fd);
    if (result) return result;
    text[total] = 0;
    return strlen(text) == total ? 0 : -74;
}

static char *desktop_line(char *text, const char *key, unsigned *out, const char *const *choices) {
    while (*key) if (*text++ != *key++) return 0;
    char *value = text;
    while (*text && *text != '\n') text++;
    if (*text != '\n') return 0;
    *text++ = 0;
    int choice = desktop_choice(value, choices);
    if (choice < 0) return 0;
    *out = (unsigned)choice;
    return text;
}

static int desktop_settings_load(struct desktop_settings *settings) {
    *settings = (struct desktop_settings){0};
    char text[DESKTOP_SETTINGS_BYTES];
    int result = desktop_read(DESKTOP_SETTINGS_DISK, text);
    if (result == -2) result = desktop_read(DESKTOP_SETTINGS_BOOT, text);
    if (result == -2) return 0;
    if (result) return result;
    struct desktop_settings parsed;
    char *next = desktop_line(text, "language=", &parsed.language, desktop_languages);
    if (next) next = desktop_line(next, "theme=", &parsed.theme, desktop_themes);
    if (next) next = desktop_line(next, "wallpaper=", &parsed.wallpaper, desktop_wallpapers);
    if (!next || *next) return -74;
    *settings = parsed;
    return 0;
}

#endif
