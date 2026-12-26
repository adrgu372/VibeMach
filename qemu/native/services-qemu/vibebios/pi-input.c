/* SPDX-License-Identifier: GPL-3.0-only */
#include "pi-drivers.h"
#include "pi-usb.h"
#include "../input.h"
_Static_assert((int)VB_PI_USB_IRQ==(int)PI_USB_IRQ,"USB IRQ ABI");
static struct vi_events events;
static void collect(int graphical){pi_usb_collect(graphical?&events:0);}
static void clear(void){events.head=events.count=0;}
static int get(struct vm_input_event *e){return vi_get(&events,e);}
static void info(struct vm_input_info *out){*out=(struct vm_input_info){pi_usb_inputs(),events.dropped};}

const struct vb_pi_input_ops vb_pi_input={
    .h=VB_PI_HEADER(VB_PI_INPUT,vb_pi_input_ops),
    .start=pi_usb_start,
    .stop=pi_usb_stop,
    .service=pi_usb_service,
    .collect=collect,
    .clear=clear,
    .get=get,
    .info=info,
    .irq=pi_usb_irq,
    .console_pending=pi_usb_console_pending,
    .getchar=pi_usb_getchar,
};
