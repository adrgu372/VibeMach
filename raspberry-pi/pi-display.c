#include "pi-display.h"
#include "vm-pi-driver.h"
#include "v3d/v3d.h"
#include "pi-console.h"
#include "console-glyphs.h"

static uint16_t src_left[PI_DISPLAY_MAX_HEIGHT],src_right[PI_DISPLAY_MAX_HEIGHT];

#define PI_MBOX_BASE UINT64_C(0x3f00b880)
#define PI_VC_LIMIT UINT64_C(0x3f000000)
#define PI_V3D_BASE UINT64_C(0x3fc00000)
#define PI_BUS_ALIAS UINT32_C(0xc0000000)
#define PI_BUS_MASK UINT32_C(0x3fffffff)
#define MMIO(offset) (*(volatile uint32_t *)(PI_MBOX_BASE + (offset)))
#define BOX_RESPONSE UINT32_C(0x80000000)

enum {
    PI_TAG_EDID = 0x30020,
    PI_TAG_ENABLE_QPU = 0x30012,
    PI_TAG_ALLOCATE = 0x40001,
    PI_TAG_GET_PHYSICAL = 0x40003,
    PI_TAG_PITCH = 0x40008,
    PI_TAG_SET_PHYSICAL = 0x48003,
    PI_TAG_SET_VIRTUAL = 0x48004,
    PI_TAG_DEPTH = 0x48005,
    PI_TAG_ORDER = 0x48006,
    PI_TAG_OFFSET = 0x48009,
    PI_TAG_VSYNC = 0x4800e
};

static volatile uint32_t property[48] __attribute__((aligned(64)));
static struct {
    volatile uint32_t *base;
    unsigned width, height, pitch, front;
    uintptr_t ram_end;
    unsigned fps, boot_width, boot_height;
    uint32_t last_flip_us;
    int vsync, failed, flip_valid;
} screen;
static struct { uintptr_t start, end; } v3d_dma;

static void cache_range(const void *start, size_t length, int invalidate) {
    uint64_t ctr;
    asm volatile("mrs %0,ctr_el0" : "=r"(ctr));
    uintptr_t line_size = 4u << ((ctr >> 16) & 15u);
    uintptr_t address = (uintptr_t)start;
    uintptr_t end = address + length;
    for (uintptr_t line = address & ~(line_size - 1); line < end; line += line_size) {
        if (invalidate) asm volatile("dc ivac,%0" :: "r"(line) : "memory");
        else asm volatile("dc cvac,%0" :: "r"(line) : "memory");
    }
    asm volatile("dsb sy" ::: "memory");
}

/* Property calls belong to CPU0, before driver startup or during its
 * foreground service. The mailbox response refers to the same buffer. */
static int property_call(unsigned words, uint32_t timeout_us) {
    property[0] = words * sizeof(uint32_t);
    property[1] = 0;
    property[words - 1] = 0;
    cache_range((const void *)property, sizeof(property), 0);
    uint32_t start = hal_get_time_us();
    while (MMIO(0x38) & UINT32_C(0x80000000))
        if (hal_get_time_us() - start >= timeout_us) return -110;
    uint32_t request = (uint32_t)(uintptr_t)property | PI_BUS_ALIAS | 8u;
    MMIO(0x20) = request;
    do {
        if (!(MMIO(0x18) & UINT32_C(0x40000000)) && MMIO(0) == request) {
            cache_range((const void *)property, sizeof(property), 1);
            return property[1] == BOX_RESPONSE ? 0 : -5;
        }
    } while (hal_get_time_us() - start < timeout_us);
    return -110;
}

static void tag(unsigned index, uint32_t id, unsigned bytes, uint32_t first, uint32_t second) {
    property[index] = id;
    property[index + 1] = bytes;
    property[index + 2] = 0;
    property[index + 3] = first;
    if (bytes >= 8) property[index + 4] = second;
}

static int response(unsigned index, unsigned length) {
    uint32_t status = property[index + 2];
    return (status & BOX_RESPONSE) && (status & ~BOX_RESPONSE) >= length;
}

uint32_t pi_display_dma_channels(void){
    tag(2,0x60001,4,0,0);
    return !property_call(7,100000)&&response(2,4)?property[5]:0;
}

int pi_board_mac(uint8_t mac[6]){
    tag(2,0x10003,6,0,0);property[6]=0;
    if(!property_call(8,100000)&&response(2,6)){
        const volatile uint8_t *src=(const volatile uint8_t *)&property[5];
        uint8_t bits=0;for(unsigned i=0;i<6;i++){mac[i]=src[i];bits|=mac[i];}
        if(bits&&!(mac[0]&1))return 0;
    }
    tag(2,0x10004,8,0,0);
    if(property_call(8,100000)||!response(2,8))return -19;
    uint64_t serial=(uint64_t)property[6]<<32|property[5];
    if(!serial)return -19;
    uint64_t hash=serial;hash^=hash>>33;hash*=UINT64_C(0xff51afd7ed558ccd);hash^=hash>>33;
    mac[0]=2;for(unsigned i=1;i<6;i++)mac[i]=(uint8_t)(hash>>(8*(i-1)));
    return 0;
}
static int supported(unsigned width, unsigned height) {
    return width >= 320 && width <= PI_DISPLAY_MAX_WIDTH && height >= 240 &&
           height <= PI_DISPLAY_MAX_HEIGHT;
}

static void preferred_mode(unsigned *width, unsigned *height) {
    static const unsigned char edid_header[8] = {0, 255, 255, 255, 255, 255, 255, 0};
    tag(2, PI_TAG_EDID, 136, 0, 0);
    if (property_call(40, 100000) || !response(2, 136) || property[5] || property[6])
        return;
    const volatile unsigned char *edid = (const volatile unsigned char *)&property[7];
    for (unsigned i = 0; i < sizeof(edid_header); i++)
        if (edid[i] != edid_header[i]) return;
    unsigned checksum = 0;
    for (unsigned i = 0; i < 128; i++) checksum += edid[i];
    if ((checksum & 255) || (!edid[54] && !edid[55])) return;
    unsigned x = edid[56] | (edid[58] & 0xf0) << 4;
    unsigned y = edid[59] | (edid[61] & 0xf0) << 4;
    if (!(edid[71] & 0x80) && supported(x, y)) {
        *width = x;
        *height = y;
    }
}

static int allocate(unsigned width, unsigned height, uint64_t minimum_address) {
    enum { PHYSICAL = 2, VIRTUAL = 7, DEPTH = 12, ORDER = 16,
           ALLOCATE = 20, PITCH = 25, OFFSET = 29 };
    tag(PHYSICAL, PI_TAG_SET_PHYSICAL, 8, width, height);
    tag(VIRTUAL, PI_TAG_SET_VIRTUAL, 8, width, height * 2);
    tag(DEPTH, PI_TAG_DEPTH, 4, 32, 0);
    tag(ORDER, PI_TAG_ORDER, 4, 0, 0); /* little-endian XRGB8888 bytes: B,G,R,X */
    tag(ALLOCATE, PI_TAG_ALLOCATE, 8, 4096, 0);
    tag(PITCH, PI_TAG_PITCH, 4, 0, 0);
    tag(OFFSET, PI_TAG_OFFSET, 8, 0, 0);
    int result = property_call(35, 100000);
    if (result) return result;
    if (!response(PHYSICAL, 8) || !response(VIRTUAL, 8) || !response(DEPTH, 4) ||
        !response(ORDER, 4) || !response(ALLOCATE, 8) || !response(PITCH, 4) ||
        !response(OFFSET, 8) || property[DEPTH + 3] != 32 || property[ORDER + 3] != 0 ||
        property[OFFSET + 3] || property[OFFSET + 4])
        return -5;
    width = property[PHYSICAL + 3];
    height = property[PHYSICAL + 4];
    unsigned virtual_width = property[VIRTUAL + 3], virtual_height = property[VIRTUAL + 4];
    unsigned pitch = property[PITCH + 3], size = property[ALLOCATE + 4];
    uintptr_t address = property[ALLOCATE + 3] & PI_BUS_MASK;
    uint64_t frame_bytes = (uint64_t)pitch * height * 2;
    if (!supported(width, height) || virtual_width < width || virtual_height < height * 2 ||
        pitch < width * 4 || pitch > 65536 || (pitch & 3) || (address & 4095) ||
        address < minimum_address || address >= PI_VC_LIMIT || frame_bytes > size ||
        frame_bytes > PI_VC_LIMIT - address)
        return -5;
    screen.base = (volatile uint32_t *)address;
    screen.width = width;
    screen.height = height;
    screen.pitch = pitch;
    /* No stale images may survive into either newly allocated page. */
    for (size_t i = 0; i < frame_bytes / sizeof(uint32_t); i++) screen.base[i] = 0;
    cache_range((const void *)screen.base, (size_t)frame_bytes, 0);
    return 0;
}

static int wait_vsync(void) {
    tag(2, PI_TAG_VSYNC, 4, 0, 0);
    int result = property_call(7, 50000);
    if (result) return result;
    return response(2, 4) ? 0 : -95;
}

int pi_display_open(uint64_t arm_ram_end, int full_hd) {
    screen.ram_end = (uintptr_t)arm_ram_end;
    unsigned width = 640, height = 480;
    tag(2, PI_TAG_GET_PHYSICAL, 8, 0, 0);
    if (!property_call(8, 100000) && response(2, 8) && supported(property[5], property[6])) {
        width = property[5];
        height = property[6];
    }
    preferred_mode(&width, &height);
    if(full_hd){width=1920;height=1080;}
    int result = allocate(width, height, arm_ram_end);
    if (result && (width != 640 || height != 480)) result = allocate(640, 480, arm_ram_end);
    if (result) return result;
    screen.boot_width = screen.width;
    screen.boot_height = screen.height;
    for (unsigned y = 0; y < screen.height; y++) {
        src_left[y] = 0;
        src_right[y] = (uint16_t)screen.width;
    }
    result = wait_vsync();
    if (result != 0 && result != -95) {
        __atomic_store_n(&screen.failed, 1, __ATOMIC_RELEASE);
        return result;
    }
    screen.vsync = !result;
    printf("[PI-DISPLAY] %ux%u double buffer; VSync tag %s\n", screen.width, screen.height,
           screen.vsync ? "available" : "unavailable");
    return 0;
}

int pi_display_info(struct vm_display_info *info) {
    if (!screen.base || __atomic_load_n(&screen.failed, __ATOMIC_ACQUIRE)) return -19;
    *info = (struct vm_display_info){screen.width, screen.height, screen.width * 4, VM_PIX_XRGB8888};
    return 0;
}

int pi_display_configure(unsigned width, unsigned height, unsigned fps) {
    if (!width && !height && !fps) {
        int r = pi_display_set_mode(screen.boot_width, screen.boot_height);
        if (r) return r;
        return pi_display_set_fps(0);
    }
    if (width) {
        int r = pi_display_set_mode(width, height);
        if (r) return r;
    }
    return pi_display_set_fps(fps);
}

int pi_display_set_fps(unsigned fps) {
    if (fps > 240) return -22;
    screen.fps = fps;
    if (!fps) screen.flip_valid = 0;
    return 0;
}

int pi_display_set_mode(unsigned width, unsigned height) {
    if (!screen.base || __atomic_load_n(&screen.failed, __ATOMIC_ACQUIRE)) return -19;
    if (!supported(width, height)) return -22;
    if (screen.width == width && screen.height == height) return 0;
    int result = allocate(width, height, screen.ram_end);
    if (result) return result;
    screen.front = 0;
    screen.failed = 0;
    screen.flip_valid = 0;
    for (unsigned y = 0; y < screen.height; y++) {
        src_left[y] = 0;
        src_right[y] = (uint16_t)screen.width;
    }
    result = wait_vsync();
    if (result == -95) {
        screen.vsync = 0;
        result = 0;
    } else if (result) {
        __atomic_store_n(&screen.failed, 1, __ATOMIC_RELEASE);
        return result;
    } else {
        screen.vsync = 1;
    }
    printf("[PI-DISPLAY] mode %ux%u double buffer\n", screen.width, screen.height);
    return 0;
}

void pi_display_damage(unsigned x,unsigned y,unsigned w,unsigned h){
    if(!screen.base)return;
    unsigned x0=x<screen.width?x:screen.width;
    unsigned x1=x+w<screen.width?x+w:screen.width;
    unsigned y1=y+h<screen.height?y+h:screen.height;
    for(unsigned r=y;r<y1;r++){
        if(x1>x0){
            if(!src_right[r]||x0<src_left[r])src_left[r]=(uint16_t)x0;
            if(x1>src_right[r])src_right[r]=(uint16_t)x1;
        }
    }
}
int pi_display_present(const uint32_t *source) {
    if (!screen.base || __atomic_load_n(&screen.failed, __ATOMIC_ACQUIRE)) return -19;
    unsigned back = screen.front ^ 1u;
    unsigned offset = back * screen.height;
    uint32_t *destination = (uint32_t *)screen.base + (size_t)offset * (screen.pitch / 4);
    unsigned words_per_row = screen.pitch / 4;
    const unsigned width = screen.width, height = screen.height, stride = width * 4u;
    int gpu_ok = 0;
    if (v3d_blit_available()) {
        for (unsigned y = 0; y < height; y++) {
            unsigned l = src_left[y], r = src_right[y];
            if (r > l) {
                cache_range((const uint8_t *)source + (size_t)y * stride + l * 4u,
                            (size_t)(r - l) * 4u, 0);
            }
        }
        if (!v3d_blit(destination, width, height, screen.pitch,
                      source, width, height, stride, 0xff000000u)) {
            gpu_ok = 1;
            for (unsigned y = 0; y < height; y++) src_left[y] = src_right[y] = 0;
        }
    }
    if (!gpu_ok) {
        for (unsigned y = 0; y < height; y++) {
            uint32_t *row = destination + (size_t)y * words_per_row;
            const uint32_t *src_row = source + (size_t)y * width;
            memcpy(row, src_row, (size_t)width * 4u);
        }
        cache_range(destination, (size_t)screen.pitch * height, 0);
    }
    if (screen.vsync) {
        if (wait_vsync()) {
            __atomic_store_n(&screen.failed, 1, __ATOMIC_RELEASE);
            return -5;
        }
        if (screen.fps && screen.flip_valid) {
            uint32_t period = 1000000u / screen.fps;
            for (unsigned guard = 0; guard < 4; guard++) {
                uint32_t now = hal_get_time_us();
                if ((uint32_t)(now - screen.last_flip_us) + period / 8u >= period) break;
                if (wait_vsync()) {
                    __atomic_store_n(&screen.failed, 1, __ATOMIC_RELEASE);
                    return -5;
                }
            }
        }
    }
    tag(2, PI_TAG_OFFSET, 8, 0, offset);
    if (property_call(8, 100000) || !response(2, 8) || property[5] || property[6] != offset) {
        __atomic_store_n(&screen.failed, 1, __ATOMIC_RELEASE);
        return -5;
    }
    screen.front = back;
    if (screen.vsync) {
        screen.last_flip_us = hal_get_time_us();
        screen.flip_valid = 1;
    }
    return 0;
}

static uint32_t v3d_address(void *context, const void *address, size_t length) {
    (void)context;
    uintptr_t begin = (uintptr_t)address;
    size_t fb_bytes = (size_t)screen.pitch * screen.height * 2u;
    uintptr_t fb_begin = (uintptr_t)screen.base;
    int in_kernel = begin >= v3d_dma.start && begin < v3d_dma.end &&
                    length <= v3d_dma.end - begin;
    int in_fb = screen.base && begin >= fb_begin && begin < fb_begin + fb_bytes &&
                length <= fb_begin + fb_bytes - begin;
    if (!length || (!in_kernel && !in_fb)) return 0;
    return (uint32_t)begin | PI_BUS_ALIAS;
}

static void v3d_clean(void *context, const void *address, size_t length) {
    (void)context;
    cache_range(address, length, 0);
}

static void v3d_invalidate(void *context, const void *address, size_t length) {
    (void)context;
    cache_range(address, length, 1);
}

static uint32_t v3d_time(void *context) {
    (void)context;
    return hal_get_time_us();
}

static int v3d_enable(void *context) {
    (void)context;
    tag(2, PI_TAG_ENABLE_QPU, 4, 1, 0);
    if (property_call(7, 100000) || !response(2, 4)) return -19;
    return property[5] == 0 ? 0 : -5;
}

static void v3d_log_message(const char *format, ...) {
    va_list args;
    va_start(args, format);
    vm_pi_vlog(format, args);
    va_end(args);
}

static uint32_t gpu_tile[4096];
static int gpu_state;
void pi_display_gpu_service(void){
    if(__atomic_load_n(&gpu_state,__ATOMIC_ACQUIRE)==1){int r=v3d_clear_begin(0xff26394d);__atomic_store_n(&gpu_state,r?-1:2,__ATOMIC_RELEASE);}
    if(__atomic_load_n(&gpu_state,__ATOMIC_ACQUIRE)==2){int r=v3d_clear_poll(gpu_tile,4096);if(r==1){__atomic_store_n(&gpu_state,3,__ATOMIC_RELEASE);printf("[PI-DISPLAY] GPU solid wallpaper tile ready\n");}else if(r<0)__atomic_store_n(&gpu_state,-1,__ATOMIC_RELEASE);}
}
int pi_display_gpu_color(uint32_t *color){
    int state=__atomic_load_n(&gpu_state,__ATOMIC_ACQUIRE);
    if(state!=3)return (state==1||state==2)?-11:-19;
    *color=gpu_tile[0];return 0;
}
int pi_display_probe_v3d(uintptr_t kernel_start, uintptr_t kernel_end) {
    if (kernel_end <= kernel_start || kernel_end > PI_VC_LIMIT) return -22;
    v3d_dma.start = kernel_start;
    v3d_dma.end = kernel_end;
    int r=v3d_probe(&(struct v3d_platform){
        .registers = (volatile uint32_t *)PI_V3D_BASE, .dma_address = v3d_address,
        .dma_clean = v3d_clean, .dma_invalidate = v3d_invalidate,
        .time_us = v3d_time, .enable_qpu = v3d_enable, .log = v3d_log_message
    });
    gpu_state=r?-1:1;return r;
}

#define PC_QUEUE 32768u
static struct {unsigned ready;unsigned char byte;} pc_queue[PC_QUEUE];
static unsigned pc_head,pc_tail,pc_lost;
static struct pc_console pc;
static int pc_started,pc_shown;
/* Read by the USB input collector on the same core as console service. */
int pi_display_console_cursor_keys(void) { return pc.cursor_keys; }

void pi_display_console_char(unsigned char ch){
    for(unsigned i=0;i<16;i++){
        unsigned h=__atomic_load_n(&pc_head,__ATOMIC_RELAXED),t=__atomic_load_n(&pc_tail,__ATOMIC_ACQUIRE);
        if(h-t>=PC_QUEUE)break;
        if(!__atomic_compare_exchange_n(&pc_head,&h,h+1,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))continue;
        unsigned at=h%PC_QUEUE;pc_queue[at].byte=ch;__atomic_store_n(&pc_queue[at].ready,1,__ATOMIC_RELEASE);return;
    }
    __atomic_add_fetch(&pc_lost,1,__ATOMIC_RELAXED);
}
static uint32_t pc_color(unsigned n){
    static const uint32_t p[16]={0x101820,0xaa3333,0x55bb66,0xd7b951,0x507bc9,0xc45cbd,0x5bc7cb,0xd9e5e9,0x61717a,0xff6666,0x8bee92,0xffe687,0x8badff,0xf394ef,0x8ffaff,0xffffff};return p[n&15];
}
static uint32_t pc_mix(uint32_t bg,uint32_t fg,unsigned a){
    unsigned r=(((bg>>16)&255)*(15-a)+((fg>>16)&255)*a)/15;
    unsigned g=(((bg>>8)&255)*(15-a)+((fg>>8)&255)*a)/15;
    unsigned b=((bg&255)*(15-a)+(fg&255)*a)/15;return (r<<16)|(g<<8)|b;
}
void pi_display_console_service(int visible){
    if(!pc_started){pc_init(&pc);pc_started=1;}
    unsigned t=__atomic_load_n(&pc_tail,__ATOMIC_RELAXED);
    for(unsigned n=0;n<4096;n++){
        unsigned at=t%PC_QUEUE;if(!__atomic_load_n(&pc_queue[at].ready,__ATOMIC_ACQUIRE))break;
        pc_feed(&pc,pc_queue[at].byte);__atomic_store_n(&pc_queue[at].ready,0,__ATOMIC_RELEASE);
        __atomic_store_n(&pc_tail,++t,__ATOMIC_RELEASE);
    }
    if(!screen.base||__atomic_load_n(&screen.failed,__ATOMIC_ACQUIRE)||!visible){pc_shown=0;return;}
    uint32_t *base=(uint32_t*)screen.base+(size_t)screen.front*screen.height*(screen.pitch/4);
    unsigned cw=screen.width/PC_W,ch=screen.height/PC_H;
    if(!cw||!ch)return;
    if(!pc_shown){
        for(unsigned y=0;y<screen.height;y++)for(unsigned x=0;x<screen.width;x++)base[(size_t)y*(screen.pitch/4)+x]=pc_color(0);
        cache_range(base,(size_t)screen.pitch*screen.height,0);pc.dirty=PC_ALL;pc_shown=1;
    }
    unsigned ox=(screen.width-cw*PC_W)/2,oy=(screen.height-ch*PC_H)/2;
    unsigned dirty=pc.dirty;pc.dirty=0;
    for(unsigned r=0;r<PC_H;r++)if(dirty&(1u<<r)){
        for(unsigned c=0;c<PC_W;c++){
            struct pc_cell v=pc.cell[r][c];uint32_t fg=pc_color(v.fg),bg=pc_color(v.bg);
            if(pc.visible&&r==pc.y&&c==(pc.x<PC_W?pc.x:PC_W-1)){uint32_t z=fg;fg=bg;bg=z;}
            unsigned idx=v.ch>=32&&v.ch<127?v.ch-32:0;
            uint32_t palette[16];for(unsigned a=0;a<16;a++)palette[a]=pc_mix(bg,fg,a);
            for(unsigned y=0;y<ch;y++){
                unsigned gy=y*MONO_GH/ch;uint32_t *dst=base+(size_t)(oy+r*ch+y)*(screen.pitch/4)+ox+c*cw;
                for(unsigned x=0;x<cw;x++){unsigned i=gy*MONO_GW+x*MONO_GW/cw;unsigned packed=mono_glyph[idx][i/2];dst[x]=palette[(i&1)?packed&15:packed>>4];}
            }
        }
        cache_range(base+(size_t)(oy+r*ch)*(screen.pitch/4),(size_t)ch*screen.pitch,0);
    }
}
