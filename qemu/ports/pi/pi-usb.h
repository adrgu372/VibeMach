#ifndef VIBEMACH_PI_USB_H
#define VIBEMACH_PI_USB_H

enum { PI_USB_IRQ = 17 };
struct vi_events;

int pi_usb_start(void);
void pi_usb_stop(void);
void pi_usb_service(void);
void pi_usb_collect(struct vi_events *graphical);
int pi_usb_irq(void);
int pi_usb_console_pending(void);
int pi_usb_getchar(void);
unsigned pi_usb_inputs(void);

#endif
