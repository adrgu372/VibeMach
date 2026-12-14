#include "pi.h"
#include "hal/hal.h"
#include "usb/dwc2_regs.h"
#include "usb/usb_hid.h"
static void (*handler)(void);
static int enabled;
void hal_irq_register_handler(int n,void (*h)(void)){if(n==17)handler=h;}
void hal_irq_enable_irq(int n){if(n==17)enabled=1;}
void pi_usb_poll(void){static uint32_t last;uint32_t now=hal_get_time_us();if(!enabled||!handler)return;if(GINTSTS&GINTMSK&(GINTSTS_PRTINT|GINTSTS_DISCONNINT|GINTSTS_HCHINT))handler();hal_usb_service();if((uint32_t)(now-last)>=10000){last=now;hal_usb_keyboard_tick();}}
