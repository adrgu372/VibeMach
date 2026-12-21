#include "desktop-settings.h"

static int save(const struct desktop_settings *settings) {
    char text[DESKTOP_SETTINGS_BYTES];
    int length = vibe_snprintf(text, sizeof(text), "language=%s\ntheme=%s\nwallpaper=%s\n",
                               desktop_languages[settings->language], desktop_themes[settings->theme],
                               desktop_wallpapers[settings->wallpaper]);
    if (length < 0 || (unsigned)length >= sizeof(text)) return -22;
    if (!vibe_create(DESKTOP_SETTINGS_DISK, text, (unsigned)length)) return 0;
    if (vibe_errno != 17) return -vibe_errno;
    struct vm_stat existing;
    if (vibe_lstat(DESKTOP_SETTINGS_DISK, &existing)) return -vibe_errno;
    if ((existing.mode & 0170000u) != 0100000u) return -22;
    return vibe_replace_file(DESKTOP_SETTINGS_DISK, text, (unsigned)length) ? -vibe_errno : 0;
}

static int select_setting(struct desktop_settings *settings, const char *key, const char *value) {
    const char *const *choices;
    unsigned *out;
    if (!strcmp(key, "language")) {
        out = &settings->language;
        choices = desktop_languages;
    } else if (!strcmp(key, "theme")) {
        out = &settings->theme;
        choices = desktop_themes;
    } else if (!strcmp(key, "wallpaper")) {
        out = &settings->wallpaper;
        choices = desktop_wallpapers;
    } else {
        return -22;
    }
    int choice = desktop_choice(value, choices);
    if (choice < 0) return -22;
    *out = (unsigned)choice;
    return 0;
}

int main(int argc, char **argv, char **envp) {
    (void)envp;
    struct desktop_settings settings;
    int result = desktop_settings_load(&settings);
    if (argc == 2 && !strcmp(argv[1], "reset")) {
        settings = (struct desktop_settings){0};
        result = save(&settings);
    } else if (!result && argc == 4 && !strcmp(argv[1], "set")) {
        result = select_setting(&settings, argv[2], argv[3]);
        if (!result) result = save(&settings);
    } else if (argc != 1 && (argc != 2 || strcmp(argv[1], "show"))) {
        vibe_printf("usage: vibesettings [show|reset|set language|theme|wallpaper VALUE]\n");
        return 2;
    }
    if (result) {
        vibe_printf("[VIBESETTINGS] error %d\n", result);
        return 1;
    }
    vibe_printf("[VIBESETTINGS] language=%s theme=%s wallpaper=%s\n", desktop_languages[settings.language],
                desktop_themes[settings.theme], desktop_wallpapers[settings.wallpaper]);
    return 0;
}
