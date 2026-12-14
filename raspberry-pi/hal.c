#include "pi.h"
#include "hal/hal.h"
#include "printf.h"
#include "string.h"
#include <stdarg.h>
#define GPIO 0x3f200000u
#define UART 0x3f201000u
#define MBOX 0x3f00b880u
extern char __image_end[],__text_start[],__text_end[],__ui_start[],__ui_end[];
static void barrier(void){asm volatile("dsb sy" ::: "memory");}
uint32_t hal_get_time_us(void){return REG(0x3f003004u);}
static void delay_us(uint32_t n){uint32_t t=hal_get_time_us();while((uint32_t)(hal_get_time_us()-t)<n)asm volatile("nop");}
void sleep_ms(uint32_t n){while(n){unsigned step=n>100?100:n;delay_us(step*1000);n-=step;}}
void gpio_set_function(int pin,int f){if(pin<0||pin>53)return;uint32_t a=GPIO+(uint32_t)(pin/10)*4,s=(uint32_t)(pin%10)*3;REG(a)=(REG(a)&~(7u<<s))|((uint32_t)(f&7)<<s);barrier();}
void gpio_set(int pin,int high){if(pin<0||pin>53)return;REG(GPIO+(high?0x1cu:0x28u)+(uint32_t)(pin/32)*4)=1u<<(pin%32);barrier();}
void gpio_set_pull_mask(uint32_t mask,int bank,int pull){if(bank<0||bank>1)return;REG(GPIO+0x94)=pull&3;delay_us(150);REG(GPIO+0x98+4u*(unsigned)bank)=mask;delay_us(150);REG(GPIO+0x94)=0;REG(GPIO+0x98+4u*(unsigned)bank)=0;barrier();}
void gpio_set_pull(int pin,int pull){if(pin>=0&&pin<=53)gpio_set_pull_mask(1u<<(pin%32),pin/32,pull);}
uint32_t pi_dma_address(void *ctx,const void *p,size_t n){(void)ctx;uintptr_t a=(uintptr_t)p;if(!n||a<0x80000u||a>=(uintptr_t)__image_end||n>(uintptr_t)__image_end-a)return 0;if(pi_cache_active&&((a<(uintptr_t)__text_end&&a+n>(uintptr_t)__text_start)||(a<(uintptr_t)__ui_end&&a+n>(uintptr_t)__ui_start)))return 0;return (uint32_t)a|0xc0000000u;}
void pi_dma_clean(void *ctx,const void *p,size_t n){(void)ctx;uintptr_t a=(uintptr_t)p&~(uintptr_t)63,end=(uintptr_t)p+n;for(;a<end;a+=64)asm volatile("dc cvac,%0"::"r"(a):"memory");barrier();}
void pi_dma_invalidate(void *ctx,const void *p,size_t n){(void)ctx;uintptr_t a=(uintptr_t)p&~(uintptr_t)63,end=(uintptr_t)p+n;barrier();for(;a<end;a+=64)asm volatile("dc ivac,%0"::"r"(a):"memory");barrier();}
static volatile uint32_t prop[64] __attribute__((aligned(64)));
static int property(unsigned words){uint32_t bus=pi_dma_address(0,(const void *)prop,sizeof(prop));if(!bus||words<3||words>64)return -1;prop[0]=words*4;prop[1]=0;pi_dma_clean(0,(const void *)prop,sizeof(prop));uint32_t start=hal_get_time_us();while(REG(MBOX+0x38)&0x80000000u)if((uint32_t)(hal_get_time_us()-start)>1000000)return -1;REG(MBOX+0x20)=bus|8;barrier();start=hal_get_time_us();while((uint32_t)(hal_get_time_us()-start)<1000000){if(REG(MBOX+0x18)&0x40000000u)continue;uint32_t val=REG(MBOX);if((val&0x3fffffffu)!=( (bus|8)&0x3fffffffu))continue;pi_dma_invalidate(0,(const void *)prop,sizeof(prop));return prop[1]==0x80000000u?0:-1;}return -1;}
static void prop_clear(void){for(unsigned i=0;i<64;i++)prop[i]=0;}
uint32_t pi_revision(void){prop_clear();prop[2]=0x10002;prop[3]=4;prop[4]=0;if(property(7)||prop[4]!=0x80000004u)return 0;return prop[5];}
int pi_enable_qpu(void *ctx){(void)ctx;prop_clear();prop[2]=0x30012;prop[3]=4;prop[4]=0;prop[5]=1;return property(7)||prop[4]!=0x80000004u?-1:0;}
uint32_t pi_gpu_time(void *ctx){(void)ctx;return hal_get_time_us();}
void pi_uart_init(void){gpio_set_function(14,4);gpio_set_function(15,4);gpio_set_pull(14,0);gpio_set_pull(15,0);REG(UART+0x30)=0;REG(UART+0x44)=0x7ff;REG(UART+0x38)=0;prop_clear();prop[2]=0x38002;prop[3]=12;prop[4]=12;prop[5]=2;prop[6]=48000000;prop[7]=0;uint32_t rate=48000000;if(!property(9)&&prop[6]>=1000000&&prop[6]<=100000000)rate=prop[6];uint32_t div=(rate*4u+57600u)/115200u;REG(UART+0x24)=div/64;REG(UART+0x28)=div%64;REG(UART+0x2c)=0x70;REG(UART+0x30)=0x301;}
/* UART is a mirror of HDMI; a wedged TX FIFO must not stall each character. */
static unsigned uart_blocked,uart_lost;
unsigned pi_uart_dropped(void){return uart_lost;}
static void uart_char(char c){
    if(REG(UART+0x18)&32){
        if(uart_blocked){uart_lost++;return;}
        uint32_t start=hal_get_time_us();
        while(REG(UART+0x18)&32)if((uint32_t)(hal_get_time_us()-start)>1000){uart_blocked=1;uart_lost++;return;}
    }
    uart_blocked=0;REG(UART)=(uint8_t)c;
}
int pi_getc(void){return REG(UART+0x18)&16?-1:(int)(REG(UART)&255);}
int pi_graphical;
void pi_putc(char c){if(c=='\n')uart_char('\r');uart_char(c);if(!pi_graphical)pi_screen_char(c);}
static void number(uint64_t u,unsigned base,unsigned width,int neg){char b[32];unsigned n=0;do{unsigned d=u%base;b[n++]=(char)(d<10?'0'+d:'a'+d-10);u/=base;}while(u&&n<sizeof(b));if(neg)pi_putc('-');while(width>n){pi_putc('0');width--;}while(n)pi_putc(b[--n]);}
void printf(const char *s,...){va_list v;va_start(v,s);while(*s){if(*s!='%'){pi_putc(*s++);continue;}s++;unsigned width=0,l=0;while(*s>='0'&&*s<='9'){width=width*10+(unsigned)(*s++-'0');if(width>32)width=32;}while(*s=='l'){l++;s++;}char c=*s;if(!c)break;s++;if(c=='s'){const char *p=va_arg(v,const char *);if(!p)p="(null)";while(*p)pi_putc(*p++);}else if(c=='c')pi_putc((char)va_arg(v,int));else if(c=='d'){int64_t n=l?va_arg(v,long):va_arg(v,int);number(n<0?(uint64_t)0-(uint64_t)n:(uint64_t)n,10,width,n<0);}else if(c=='x'||c=='u'){uint64_t n=l?va_arg(v,unsigned long):va_arg(v,unsigned);number(n,c=='x'?16:10,width,0);}else if(c=='p'){number((uintptr_t)va_arg(v,void *),16,width,0);}else pi_putc(c);}va_end(v);if(!pi_graphical)pi_screen_flush();}
/* Allocate framebuffer only through firmware; check geometry and non-overlap. */
uint32_t *pi_fb;unsigned pi_w,pi_h,pi_pitch,pi_vh;
static unsigned screen_cached;
void pi_screen_clean(const void *p,size_t n){if(screen_cached)pi_dma_clean(0,p,n);else barrier();}
int pi_screen_set_offset(unsigned y){
    if(!pi_fb||y>pi_vh-pi_h)return -1;
    prop_clear();prop[2]=0x48009;prop[3]=8;prop[4]=8;prop[5]=0;prop[6]=y;
    return property(8)||prop[4]!=0x80000008u||prop[5]!=0||prop[6]!=y?-1:0;
}
int pi_screen_get_offset(unsigned *y){
    prop_clear();prop[2]=0x40009;prop[3]=8;prop[4]=0;
    if(property(8)||prop[4]!=0x80000008u||prop[5]!=0||prop[6]>pi_vh-pi_h)return -1;
    *y=prop[6];return 0;
}
static int screen_allocate(unsigned width,unsigned physical_h,unsigned height){prop_clear();unsigned a=2;
#define TAG2(tag,b,c) do{prop[a++]=tag;prop[a++]=8;prop[a++]=8;prop[a++]=(b);prop[a++]=(c);}while(0)
#define TAG1(tag,b) do{prop[a++]=tag;prop[a++]=4;prop[a++]=4;prop[a++]=(b);}while(0)
TAG2(0x48003,width,physical_h);TAG2(0x48004,width,height);TAG2(0x48009,0,0);TAG1(0x48005,32);TAG1(0x48006,1);unsigned fi=a;TAG2(0x40001,4096,0);unsigned pi=a;prop[a++]=0x40008;prop[a++]=4;prop[a++]=0;prop[a++]=0;prop[a++]=0;
#undef TAG1
#undef TAG2
if(property(a))return -1;
uint32_t addr=prop[fi+3]&0x3fffffffu,w=prop[5],h=prop[6],vh=prop[11],pitch=prop[pi+3];
if(prop[4]!=0x80000008u||prop[9]!=0x80000008u||prop[14]!=0x80000008u||prop[19]!=0x80000004u||prop[23]!=0x80000004u||prop[fi+2]!=0x80000008u||prop[pi+2]!=0x80000004u||prop[10]!=w||vh<h||vh>2160||prop[15]!=0||prop[16]!=0||prop[20]!=32||prop[24]!=1||w!=width||h!=physical_h||pitch<w*4||pitch>8192||pitch%4||addr<(uintptr_t)__image_end||addr>=0x20000000u||(uint64_t)pitch*vh>prop[fi+4]||(uint64_t)addr+(uint64_t)pitch*vh>0x20000000u)return -1;
pi_fb=(void *)(uintptr_t)addr;pi_w=w;pi_h=h;pi_pitch=pitch/4;pi_vh=vh;
return 0;
}
void pi_screen_init(void){
    unsigned long el,ctl;asm volatile("mrs %0,CurrentEL":"=r"(el));
    if(el==8)asm volatile("mrs %0,sctlr_el2":"=r"(ctl));else asm volatile("mrs %0,sctlr_el1":"=r"(ctl));
    screen_cached=(ctl&4)!=0&&!pi_cache_active;
    /* Full-HD is a real 1920x1080 framebuffer, not scaling. If allocation
     * fails, request 720p; preserve the actually returned pitch and geometry. */
    if(screen_allocate(1920,1080,2160)&&screen_allocate(1920,1080,1080)&&
       screen_allocate(1280,720,1440)&&screen_allocate(1280,720,720))return;
    if(pi_h%20==0&&pi_vh>=2*pi_h){
        if(pi_screen_set_offset(20)||pi_screen_set_offset(0)){
            unsigned w=pi_w,h=pi_h;
            pi_fb=0;if(screen_allocate(w,h,h))return;
            pi_vh=pi_h;
        }
    }
    unsigned used=(pi_h%20==0&&pi_vh>=2*pi_h)?2*pi_h:pi_h;
    for(unsigned y=0;y<used;y++)for(unsigned x=0;x<pi_pitch;x++)pi_fb[(size_t)y*pi_pitch+x]=0xff14263a;
    pi_screen_clean(pi_fb,(size_t)pi_pitch*4*used);pi_screen_start();
}
