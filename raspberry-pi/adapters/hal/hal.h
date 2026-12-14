#ifndef PI_HAL_H
#define PI_HAL_H
#include <stddef.h>
#include <stdint.h>
#define GPIO_OUTPUT 1
#define GPIO_ALT3 7
#define GPIO_PULL_NONE 0
#define GPIO_PULL_UP 2
uint32_t hal_get_time_us(void);
void sleep_ms(uint32_t);
void gpio_set_function(int,int);
void gpio_set(int,int);
void gpio_set_pull(int,int);
void gpio_set_pull_mask(uint32_t,int,int);
void hal_irq_register_handler(int,void (*)(void));
void hal_irq_enable_irq(int);
int hal_usb_init(void);
void hal_usb_service(void);
int hal_usb_get_device_count(void);
int hal_usb_get_device_info(int,uint16_t *,uint16_t *,char *,int);
int hal_usb_keyboard_poll(uint8_t *,int);
int hal_usb_mouse_poll(uint8_t *,int);
void hal_usb_keyboard_tick(void);
int hal_blk_init(void);
int hal_blk_read(uint32_t,void *,uint32_t);
int hal_blk_write(uint32_t,const void *,uint32_t);
#define GPIO_ALT0 4
#endif
