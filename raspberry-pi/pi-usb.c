#include "pi-usb.h"
#include "vibebios/pi-drivers.h"
#include "vm-pi-driver.h"
#include <linux/input-event-codes.h>
#include "input.h"
#include "usb/dwc2_regs.h"
#include "usb/usb_hid.h"
#include "usb/usb_types.h"

#define PI_GPU_IRQ_PENDING (*(volatile uint32_t *)UINT64_C(0x3f00b204))
#define PI_GPU_IRQ_ENABLE (*(volatile uint32_t *)UINT64_C(0x3f00b210))
#define PI_GPU_IRQ_DISABLE (*(volatile uint32_t *)UINT64_C(0x3f00b21c))
#define PI_GPU_USB (1u << 9)

enum { CONSOLE_QUEUE = 64 };
static void (*usb_interrupt)(void);
static uint8_t input[CONSOLE_QUEUE], previous_keys[6], previous_modifiers, previous_buttons;
static unsigned read_index, write_index;
static unsigned attached;
static int started;
void hal_irq_register_handler(int irq, void (*handler)(void)) {
    if (irq == PI_USB_IRQ) usb_interrupt = handler;
}

void hal_irq_enable_irq(int irq) {
    if (irq == PI_USB_IRQ && usb_interrupt) PI_GPU_IRQ_ENABLE = PI_GPU_USB;
}

int pi_usb_irq(void) {
    if (!usb_interrupt || !(PI_GPU_IRQ_PENDING & PI_GPU_USB)) return 0;
    usb_interrupt();
    return 1;
}

int pi_usb_start(void) {
    if (hal_usb_init()) return -1;
    started = 1;
    return 0;
}

void pi_usb_stop(void) {
    if (!started) return;
    PI_GPU_IRQ_DISABLE = PI_GPU_USB;
    GINTMSK = 0;
    HAINTMSK = 0;
    GAHBCFG &= ~GAHBCFG_GLBL_INTR_EN;
    asm volatile("dsb sy" ::: "memory");
    usb_interrupt = 0;
    started = 0;
}

/* USB HID boot protocol usages for the serial-style shell. */
static int key_to_char(uint8_t key, uint8_t modifiers) {
    int shift = (modifiers & 0x22u) != 0;
    if (key >= 4 && key <= 29) {
        if (modifiers & 0x11u) return key - 3;
        return (shift ? 'A' : 'a') + key - 4;
    }
    if (key >= 30 && key <= 39)
        return (shift ? "!@#$%^&*()" : "1234567890")[key - 30];
    switch (key) {
    case 40: case 88: return '\r';
    case 41: return 27;
    case 42: return '\b';
    case 43: return '\t';
    case 44: return ' ';
    case 45: return shift ? '_' : '-';
    case 46: return shift ? '+' : '=';
    case 47: return shift ? '{' : '[';
    case 48: return shift ? '}' : ']';
    case 49: case 100: return shift ? '|' : '\\';
    case 51: return shift ? ':' : ';';
    case 52: return shift ? '"' : '\'';
    case 53: return shift ? '~' : '`';
    case 54: return shift ? '<' : ',';
    case 55: return shift ? '>' : '.';
    case 56: return shift ? '?' : '/';
    default: return -1;
    }
}

static void enqueue_console(int c) {
    if (c >= 0 && write_index - read_index < CONSOLE_QUEUE)
        input[write_index++ % CONSOLE_QUEUE] = (uint8_t)c;
}

static void keyboard_report(const uint8_t report[8], struct vi_events *graphical) {
    static const uint16_t key_codes[] = {
        [4] = KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J,
        KEY_K, KEY_L, KEY_M, KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U,
        KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z, KEY_1, KEY_2, KEY_3, KEY_4, KEY_5,
        KEY_6, KEY_7, KEY_8, KEY_9, KEY_0, KEY_ENTER, KEY_ESC, KEY_BACKSPACE,
        KEY_TAB, KEY_SPACE, KEY_MINUS, KEY_EQUAL, KEY_LEFTBRACE, KEY_RIGHTBRACE,
        KEY_BACKSLASH, KEY_102ND, KEY_SEMICOLON, KEY_APOSTROPHE, KEY_GRAVE,
        KEY_COMMA, KEY_DOT, KEY_SLASH, KEY_CAPSLOCK,
        [58] = KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5, KEY_F6, KEY_F7, KEY_F8, KEY_F9, KEY_F10, KEY_F11, KEY_F12,
        [73] = KEY_INSERT, KEY_HOME, KEY_PAGEUP, KEY_DELETE, KEY_END, KEY_PAGEDOWN,
        [79] = KEY_RIGHT, KEY_LEFT, KEY_DOWN, KEY_UP,
        [88] = KEY_KPENTER, [100] = KEY_102ND
    };
    static const uint16_t modifiers[] = {
        KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT, KEY_LEFTMETA,
        KEY_RIGHTCTRL, KEY_RIGHTSHIFT, KEY_RIGHTALT, KEY_RIGHTMETA
    };
    /* A rollover/error report leaves the last stable set intact. */
    for (unsigned i = 2; i < 8; i++) if (report[i] && report[i] < 4) return;
    if (graphical) {
        for (unsigned i = 0; i < 8; i++)
            if ((previous_modifiers ^ report[0]) & (1u << i))
                vi_put(graphical, (struct vm_input_event){VM_EV_KEY, modifiers[i], (report[0] >> i) & 1});
        for (unsigned i = 0; i < 6; i++) {
            unsigned key = previous_keys[i];
            if (key >= sizeof(key_codes) / sizeof(key_codes[0]) || !key_codes[key]) continue;
            int held = 0;
            for (unsigned j = 2; j < 8; j++) held |= report[j] == key;
            if (!held) vi_put(graphical, (struct vm_input_event){VM_EV_KEY, key_codes[key], 0});
        }
    }
    for (unsigned i = 2; i < 8; i++) {
        unsigned key = report[i];
        if (!key) continue;
        int held = 0;
        for (unsigned j = 0; j < 6; j++) held |= previous_keys[j] == key;
        for (unsigned j = 2; j < i; j++) held |= report[j] == key;
        if (held) continue;
        if (graphical) {
            if (key < sizeof(key_codes) / sizeof(key_codes[0]) && key_codes[key])
                vi_put(graphical, (struct vm_input_event){VM_EV_KEY, key_codes[key], 1});
        } else {
            const char *seq=0;
            switch(key){case 73:seq="\033[2~";break;case 74:seq="\033[H";break;case 75:seq="\033[5~";break;case 76:seq="\033[3~";break;case 77:seq="\033[F";break;case 78:seq="\033[6~";break;}
            if (key >= 79 && key <= 82) {
                if (write_index - read_index <= CONSOLE_QUEUE - 3) {
                    enqueue_console(27);
                    enqueue_console(vb_pi_display.console_cursor_keys() ? 'O' : '[');
                    enqueue_console("CDBA"[key - 79]);
                }
            } else if(seq){while(*seq)enqueue_console(*seq++);}
            else {int ch=key_to_char((uint8_t)key,report[0]);if(ch>=0){if(report[0]&0x44)enqueue_console(27);enqueue_console(ch);}}
        }
    }
    previous_modifiers = report[0];
    memcpy(previous_keys, report + 2, sizeof(previous_keys));
}

static void mouse_report(const uint8_t report[4], unsigned length, struct vi_events *graphical) {
    if (graphical) {
        for (unsigned button = 0; button < 3; button++)
            if ((report[0] ^ previous_buttons) & (1u << button))
                vi_put(graphical, (struct vm_input_event){VM_EV_KEY, BTN_LEFT + button,
                                                        (report[0] >> button) & 1});
        if (report[1]) vi_put(graphical, (struct vm_input_event){VM_EV_REL, REL_X, (int8_t)report[1]});
        if (report[2]) vi_put(graphical, (struct vm_input_event){VM_EV_REL, REL_Y, (int8_t)report[2]});
        if (length == 4 && report[3])
            vi_put(graphical, (struct vm_input_event){VM_EV_REL, REL_WHEEL, (int8_t)report[3]});
    }
    previous_buttons = report[0];
}

void pi_usb_service(void) {
    static uint32_t last_tick;
    if (!started) return;
    uint32_t now = hal_get_time_us();
    if (now - last_tick >= 10000) {
        last_tick = now;
        hal_usb_keyboard_tick();
    }
    hal_usb_service();
}

void pi_usb_collect(struct vi_events *graphical) {
    if (!started) return;
    attached = !!usb_state.keyboard_addr + !!usb_state.mouse_addr;
    if (graphical) read_index = write_index;
    /* A fixed drain budget keeps the scheduler critical section bounded. */
    for (unsigned i = 0; i < 8; i++) {
        uint8_t keyboard[8], mouse[4];
        int keys = hal_usb_keyboard_poll(keyboard, sizeof(keyboard));
        int motion = hal_usb_mouse_poll(mouse, sizeof(mouse));
        if (keys == sizeof(keyboard)) keyboard_report(keyboard, graphical);
        if (motion >= 3) mouse_report(mouse, (unsigned)motion, graphical);
        if (keys <= 0 && motion <= 0) break;
    }
}

int pi_usb_console_pending(void) { return read_index != write_index; }

int pi_usb_getchar(void) {
    if (!pi_usb_console_pending()) return -1;
    return input[read_index++ % CONSOLE_QUEUE];
}

unsigned pi_usb_inputs(void) { return attached; }
