#ifndef VM_USB_MOUSE_PACKET_H
#define VM_USB_MOUSE_PACKET_H
#include <stdint.h>
#include "usb_types.h"
/* HID mouse report parsing. The report descriptor decides where buttons,
 * relative X/Y and the wheel live (including report IDs, wide axes and
 * extended reports). A standard boot/report layout remains the fallback. */
static inline int32_t usb_hid_signed_value(uint32_t value, int size) {
    if (size <= 0) return (int32_t)value;
    if (size == 1) return (int8_t)value;
    if (size == 2) return (int16_t)value;
    return (int32_t)value;
}

static inline int usb_mouse_layout_score(const usb_mouse_layout_t *l) {
    if (!l || !l->valid) return -1;
    int score = 4;
    if (l->wheel_bit >= 0) score += 8;
    if (l->buttons_bit >= 0) score += 2;
    if (l->report_id) score += 1;
    return score;
}

static inline int usb_mouse_parse_layout(const uint8_t *d, int len, usb_mouse_layout_t *out) {
    if (!d || len <= 0 || !out) return 0;
    usb_mouse_layout_t l = {0}, best = {0};
    l.x_bit = l.y_bit = l.wheel_bit = -1;
    l.buttons_bit = -1;
    l.valid = 0;
    int best_score = -1;
    int usage_page = 0, report_size = 0, report_count = 0, report_id = 0;
    int logical_min = 0, bit = 0;
    int usages[32], nusages = 0, usage_min = -1, usage_max = -1;
    int pos = 0;
    while (pos < len) {
        uint8_t prefix = d[pos++];
        int size = prefix & 3;
        if (size == 3) size = 4;
        if (pos + size > len) break;
        uint32_t value = 0;
        for (int i = 0; i < size; ++i) value |= (uint32_t)d[pos + i] << (8 * i);
        pos += size;
        int type = (prefix >> 2) & 3;
        int tag = (prefix >> 4) & 15;
        if (type == 0 && tag == 8) { /* Input */
            int constant = (value & 1u) != 0;
            if (!constant && report_size > 0 && report_count > 0) {
                int fields = report_count > 64 ? 64 : report_count;
                for (int f = 0; f < fields; ++f) {
                    int usage = -1;
                    int page = usage_page;
                    if (nusages > 0) usage = usages[f < nusages ? f : nusages - 1];
                    else if (usage_min >= 0) usage = usage_min + f;
                    if (usage_min >= 0 && usage_max >= 0 && usage > usage_max) usage = usage_max;
                    if (usage > 0xffff) { page = (usage >> 16) & 0xffff; usage &= 0xffff; }
                    int at = bit + f * report_size;
                    if (page == 1 && usage == 0x30) { l.x_bit = at; l.x_bits = report_size; l.x_signed = logical_min < 0; }
                    else if (page == 1 && usage == 0x31) { l.y_bit = at; l.y_bits = report_size; l.y_signed = logical_min < 0; }
                    else if (page == 1 && usage == 0x38) { l.wheel_bit = at; l.wheel_bits = report_size; l.wheel_signed = logical_min < 0; }
                    else if (page == 9) {
                        if (l.buttons_bit < 0) l.buttons_bit = at;
                        l.buttons_count += report_size;
                    }
                }
            }
            int64_t next = (int64_t)bit + (int64_t)report_size * report_count;
            if (next > 2048) next = 2048;
            bit = (int)next;
            nusages = 0; usage_min = usage_max = -1;
        } else if (type == 0) {
            nusages = 0; usage_min = usage_max = -1;
        } else if (type == 1) { /* global */
            switch (tag) {
                case 0: usage_page = (int)value; break;
                case 1: logical_min = usb_hid_signed_value(value, size); break;
                case 7: report_size = (int)value; break;
                case 8:
                    l.report_id = report_id;
                    l.bits = bit;
                    l.valid = l.x_bit >= 0 && l.y_bit >= 0;
                    if (l.valid) {
                        int score = usb_mouse_layout_score(&l);
                        if (score > best_score) { best = l; best_score = score; }
                    }
                    report_id = (int)value;
                    bit = 0;
                    l = (usb_mouse_layout_t){0};
                    l.x_bit = l.y_bit = l.wheel_bit = -1;
                    l.buttons_bit = -1;
                    break;
                case 9: report_count = (int)value; break;
                default: break;
            }
        } else if (type == 2) { /* local */
            if (tag == 0) { if (nusages < 32) usages[nusages++] = (int)value; }
            else if (tag == 1) usage_min = (int)value;
            else if (tag == 2) usage_max = (int)value;
        }
    }
    l.report_id = report_id;
    l.bits = bit;
    l.valid = l.x_bit >= 0 && l.y_bit >= 0;
    if (l.valid) {
        int score = usb_mouse_layout_score(&l);
        if (score > best_score) { best = l; best_score = score; }
    }
    if (best_score < 0) return 0;
    *out = best;
    return 1;
}

static inline int usb_mouse_extract(const uint8_t *raw, unsigned n, int bit, int bits, int is_signed) {
    if (bits <= 0 || bit < 0 || bits > 32) return 0;
    unsigned byte = (unsigned)bit / 8u;
    unsigned shift = (unsigned)bit % 8u;
    if (byte >= n) return 0;
    int need = (int)((shift + (unsigned)bits + 7u) / 8u);
    if (need > 4) need = 4;
    uint32_t v = 0;
    for (int i = 0; i < need; ++i)
        if (byte + (unsigned)i < n) v |= (uint32_t)raw[byte + (unsigned)i] << (8 * i);
    if (shift) v >>= shift;
    if (bits < 32) v &= (UINT32_C(1) << bits) - 1u;
    if (is_signed && bits > 0 && bits < 32 && (v & (UINT32_C(1) << (bits - 1))))
        v |= ~((UINT32_C(1) << bits) - 1u);
    return is_signed ? (int)(int32_t)v : (int)v;
}

static inline int usb_mouse_clamp8(int v) {
    if (v > 127) return 127;
    if (v < -127) return -127;
    return v;
}

static inline unsigned usb_mouse_normalize_layout(const uint8_t *raw, unsigned n,
                                                  const usb_mouse_layout_t *layout,
                                                  uint8_t out[4]) {
    if (!raw || n < 1 || !out) return 0;
    if (layout && layout->valid) {
        unsigned payload = 0;
        if (layout->report_id > 0) {
            if (raw[0] != (uint8_t)layout->report_id) return 0;
            payload = 1;
        }
        const uint8_t *p = raw + payload;
        unsigned pn = n - payload;
        if (!pn) return 0;
        int buttons = layout->buttons_bit >= 0 ? usb_mouse_extract(p, pn, layout->buttons_bit,
                    layout->buttons_count > 3 ? 3 : layout->buttons_count, 0) : 0;
        /* Wide relative axes (12/16-bit) still report ordinary small deltas.
         * Shifting them down to 8 bits would drop +movement to zero and turn
         * tiny negative reports into -1; clamp instead so movement stays 1:1. */
        int x = usb_mouse_extract(p, pn, layout->x_bit, layout->x_bits, layout->x_signed);
        int y = usb_mouse_extract(p, pn, layout->y_bit, layout->y_bits, layout->y_signed);
        out[0] = (uint8_t)(buttons & 7);
        out[1] = (uint8_t)(int8_t)usb_mouse_clamp8(x);
        out[2] = (uint8_t)(int8_t)usb_mouse_clamp8(y);
        if (layout->wheel_bit >= 0) {
            int w = usb_mouse_extract(p, pn, layout->wheel_bit, layout->wheel_bits, layout->wheel_signed);
            if (w > 4 || w < -4) w = w > 0 ? 1 : -1;
            out[3] = (uint8_t)(int8_t)usb_mouse_clamp8(w);
            return 4;
        }
        out[3] = 0;
        return 3;
    }
    /* Fallback for descriptors not available at enumeration time. */
    if (n < 3) return 0;
    out[0] = raw[0] & 7u; out[1] = raw[1]; out[2] = raw[2];
    if (n >= 4) { out[3] = raw[3]; return 4; }
    out[3] = 0;
    return 3;
}

static inline unsigned usb_mouse_normalize(const uint8_t *raw, unsigned n,
                                           int boot, uint8_t out[4]) {
    (void)boot;
    return usb_mouse_normalize_layout(raw, n, 0, out);
}
#endif
