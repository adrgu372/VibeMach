#ifndef VM_USB_MOUSE_PACKET_H
#define VM_USB_MOUSE_PACKET_H
#include <stdint.h>
/* Boot mouse: buttons, signed X, signed Y. A negotiated boot mouse
 * may have the common four-byte wheel extension. Unknown longer
 * reports are not wheel-compatible; preserve legacy XYZ motion only. */
static inline unsigned usb_mouse_normalize(const uint8_t *raw,unsigned n,
                                           int boot,uint8_t out[4]){
    if(n<3)return 0;
    out[0]=raw[0]&7u;out[1]=raw[1];out[2]=raw[2];
    out[3]=(boot&&n==4)?raw[3]:0;
    return (boot&&n==4)?4u:3u;
}
#endif
