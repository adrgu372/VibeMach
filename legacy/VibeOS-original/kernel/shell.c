/*
 * VibeOS Shell Bootstrap
 *
 * Launches /bin/splash on boot, which then launches desktop.
 * Falls back to recovery shell if splash/desktop not found.
 */

#include "shell.h"
#include "console.h"
#include "keyboard.h"
#include "string.h"
#include "printf.h"
#include "fb.h"
#include "vfs.h"
#include "process.h"
#include "klog.h"
#include "memory.h"
#include <stddef.h>

#ifdef TARGET_PI
#include "hal/pizero2w/usb/usb_hid.h"
#endif

// Key codes (from user/lib/vibe.h)
#define KEY_UP     0x100
#define KEY_DOWN   0x101
#define KEY_PGUP   0x107
#define KEY_PGDN   0x108

// Boot configuration
typedef struct {
    int splash_enabled;      // 1 = show splash, 0 = skip
    int wifi_auto;           // 1 = enable configured WiFi at boot (Pi)
    int ssh_auto;            // 1 = sshd --auto, requires wifi=on
    char boot_target[64];    // "/bin/desktop" or "/bin/vibesh"
} boot_config_t;

static void parse_boot_config(boot_config_t *cfg) {
    // Defaults
    cfg->splash_enabled = 1;
    cfg->wifi_auto = 0;
    cfg->ssh_auto = 0;
    strcpy(cfg->boot_target, "/bin/desktop");

    // Try to read /etc/boot.cfg
    vfs_node_t *file = vfs_lookup("/etc/boot.cfg");
    if (!file) return;

    char buf[1024];
    int len = vfs_read(file, buf, sizeof(buf) - 1, 0);
    if (len <= 0) return;
    buf[len] = '\0';

    // Parse line by line
    char *line = buf;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next) *next++ = '\0';
        size_t line_len = strlen(line);
        if (line_len && line[line_len - 1] == '\r') line[line_len - 1] = '\0';

        // Skip comments and empty lines
        if (*line == '#' || *line == '\0') {
            line = next;
            continue;
        }

        // Parse key=value
        char *eq = strchr(line, '=');
        if (eq) {
            *eq = '\0';
            char *key = line;
            char *val = eq + 1;

            if (strcmp(key, "splash") == 0) {
                cfg->splash_enabled = (strcmp(val, "on") == 0);
            } else if (strcmp(key, "wifi") == 0) {
                cfg->wifi_auto = (strcmp(val, "on") == 0);
            } else if (strcmp(key, "ssh") == 0) {
                cfg->ssh_auto = (strcmp(val, "on") == 0);
            } else if (strcmp(key, "boot") == 0) {
                if (strcmp(val, "vibesh") == 0) {
                    strcpy(cfg->boot_target, "/bin/vibesh");
                } else {
                    strcpy(cfg->boot_target, "/bin/desktop");
                }
            }
        }
        line = next;
    }
}

void shell_init(void) {
    // Nothing to initialize
}

static int line_has(const char *buf, size_t start, size_t end, const char *f) {
    size_t fl = strlen(f);
    if (fl == 0 || end - start < fl) return 0;
    for (size_t i = start; i + fl <= end; i++) {
        if (memcmp(buf + i, f, fl) == 0) return 1;
    }
    return 0;
}

void shell_run(void) {
    // Parse boot configuration
    boot_config_t cfg;
    parse_boot_config(&cfg);

    // Persist boot log to SD so it can be read on a PC without photos
    klog_save("/vibeos.log");

#ifdef TARGET_PI
    // Auto-connect WiFi in the background (reads /etc/wifi.conf).
    // Spawn without waiting so boot is not blocked by join/DHCP.
    if (cfg.wifi_auto && cfg.ssh_auto) {
        /* One owner for connection/reconnection; do not spawn wifi auto too. */
        static char *sargv[] = { "/bin/sshd", "--auto", NULL };
        int spid = process_create("/bin/sshd", 2, sargv);
        if (spid >= 0) process_start(spid);
        else printf("[BOOT] SSH autostart failed\n");
    } else if (cfg.wifi_auto) {
        static char *wargv[] = { "/bin/wifi", "auto", NULL };
        int wpid = process_create("/bin/wifi", 2, wargv);
        if (wpid >= 0) {
            process_start(wpid);
        }
    }
#endif

    int result = -1;

    if (cfg.splash_enabled) {
        // Try splash with boot target as argument
        vfs_node_t *splash = vfs_lookup("/bin/splash");
        if (splash) {
            char *argv[] = { "/bin/splash", cfg.boot_target, NULL };
            result = process_exec_args("/bin/splash", 2, argv);
        }
    }

    // If splash disabled or not found, boot directly to target
    if (result < 0) {
        vfs_node_t *target = vfs_lookup(cfg.boot_target);
        if (target) {
            result = process_exec(cfg.boot_target);
        } else {
            // Fall back to vibesh if target not found
            vfs_node_t *vibesh = vfs_lookup("/bin/vibesh");
            if (vibesh) {
                console_puts("Boot target not found, starting vibesh...\n\n");
                result = process_exec("/bin/vibesh");
            } else {
                console_set_color(COLOR_RED, COLOR_BLACK);
                console_puts("ERROR: No bootable target found!\n");
                console_set_color(COLOR_WHITE, COLOR_BLACK);
                console_puts("Make sure to run 'make' to build userspace programs.\n");
            }
        }
    }

    if (result != 0) {
        console_puts("\nProgram exited with status ");
        printf("%d\n", result);
    }

    // Fallback: minimal recovery loop
    console_puts("\n[Recovery Mode - 'gui', 'dmesg [filter]', 'save' = log to SD, 'reboot']\n");
    klog_save("/vibeos.log");

    char cmd[64];
    int pos = 0;

    while (1) {
        console_set_color(COLOR_RED, COLOR_BLACK);
        console_puts("recovery> ");
        console_set_color(COLOR_WHITE, COLOR_BLACK);

        pos = 0;
        while (1) {
            int c = keyboard_getc();
            if (c < 0) {
                // No input - sleep until next interrupt
                asm volatile("wfi");
                continue;
            }

            if (c == '\r' || c == '\n') {
                console_putc('\n');
                cmd[pos] = '\0';
                break;
            } else if ((c == '\b' || c == 127) && pos > 0) {
                pos--;
                console_putc('\b');
                console_putc(' ');
                console_putc('\b');
            } else if (c >= 32 && c < 127 && pos < 63) {
                cmd[pos++] = (char)c;
                console_putc((char)c);
            }
        }

        if (strcmp(cmd, "gui") == 0) {
            process_exec("/bin/desktop");
        } else if (strcmp(cmd, "vibesh") == 0) {
            process_exec("/bin/vibesh");
        } else if (strcmp(cmd, "save") == 0) {
            klog_save("/vibeos.log");
        } else if (strcmp(cmd, "reboot") == 0) {
            console_puts("Rebooting not implemented. Please close QEMU.\n");
        } else if (strcmp(cmd, "dmesg") == 0 || strncmp(cmd, "dmesg ", 7) == 0) {
            // Interactive kernel log viewer
            const char *filter = (cmd[5] == ' ') ? cmd + 6 : NULL;
            size_t log_size = klog_size();
            if (log_size == 0) {
                console_puts("(kernel log empty)\n");
            } else {
                // Static buffer: recovery dmesg must work even with a corrupt heap
                static char log_buf[65536 + 1];
                {
                    size_t bytes_read = klog_read(log_buf, 0, log_size);
                    log_buf[bytes_read] = '\0';

                    // Build line index (only matching lines when filtered)
                    #define DMESG_MAX_LINES 4096
                    static size_t line_off[DMESG_MAX_LINES];
                    static size_t line_end[DMESG_MAX_LINES];
                    int line_count = 0;
                    size_t ls = 0;
                    for (size_t i = 0; i <= bytes_read && line_count < DMESG_MAX_LINES; i++) {
                        if (i == bytes_read || log_buf[i] == '\n') {
                            if (i > ls && (!filter || line_has(log_buf, ls, i, filter))) {
                                line_off[line_count] = ls;
                                line_end[line_count] = i;
                                line_count++;
                            }
                            ls = i + 1;
                        }
                    }
                    if (line_count == 0) {
                        console_puts("(no matching lines)\n");
                        continue;
                    }

                    int rows = console_rows();
                    int cols = console_cols();
                    int view_rows = rows - 1;
                    int top_line = (line_count > view_rows) ? line_count - view_rows : 0;

                    console_clear();
                    console_set_cursor_enabled(0);

                    int running = 1;
                    while (running) {
                        // Draw visible lines
                        for (int i = 0; i < view_rows; i++) {
                            console_set_cursor(i, 0);
                            console_clear_to_eol();
                            int idx = top_line + i;
                            if (idx < line_count) {
                                size_t start = line_off[idx];
                                size_t end = line_end[idx];
                                if (end > start && log_buf[end - 1] == '\n') end--;
                                int col = 0;
                                for (size_t j = start; j < end && col < cols; j++) {
                                    char c = log_buf[j];
                                    if (c >= 32 && c < 127) {
                                        console_putc(c);
                                        col++;
                                    }
                                }
                            }
                        }

                        // Status bar
                        console_set_cursor(rows - 1, 0);
                        console_set_color(COLOR_BLACK, COLOR_WHITE);
                        printf(" dmesg: %d-%d/%d  q:quit j/k:scroll g/G:top/end ",
                               top_line + 1,
                               (top_line + view_rows > line_count) ? line_count : top_line + view_rows,
                               line_count);
                        console_clear_to_eol();
                        console_set_color(COLOR_WHITE, COLOR_BLACK);

                        // Wait for key
                        int c;
                        while ((c = keyboard_getc()) < 0) {
                            asm volatile("wfi");
                        }

                        switch (c) {
                            case 'q': case 'Q': case 27:
                                running = 0;
                                break;
                            case 'k': case KEY_UP:
                                if (top_line > 0) top_line--;
                                break;
                            case 'j': case KEY_DOWN:
                                if (top_line < line_count - view_rows) top_line++;
                                break;
                            case 'g':
                                top_line = 0;
                                break;
                            case 'G':
                                top_line = (line_count > view_rows) ? line_count - view_rows : 0;
                                break;
                            case 'u': case KEY_PGUP:
                                top_line -= view_rows;
                                if (top_line < 0) top_line = 0;
                                break;
                            case 'd': case ' ': case KEY_PGDN:
                                top_line += view_rows;
                                if (top_line > line_count - view_rows) top_line = line_count - view_rows;
                                if (top_line < 0) top_line = 0;
                                break;
                        }
                    }

                    console_set_cursor_enabled(1);
                    console_clear();
                }
            }
#ifdef TARGET_PI
        } else if (strcmp(cmd, "usbstats") == 0) {
            usb_hid_print_stats();
#endif
        } else if (pos > 0) {
            console_puts("Unknown command. Try 'gui', 'vibesh', 'dmesg', or 'reboot'.\n");
        }
    }
}
