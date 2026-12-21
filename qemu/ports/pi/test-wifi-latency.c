/* Host-side mocked SDPCM transport tests. No radio or hardware claimed. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "wifi-usb/kernel/cyw43.c"
#undef printf
static uint32_t clock_us, read_calls, write_calls, sleeps, awake=1;
static uint8_t response[68];
static int response_stage, inject, flood;
static uint16_t sent_id;
static uint32_t sent_cmd;
uint32_t hal_get_time_us(void){return clock_us;}
void sleep_ms(uint32_t n){sleeps++;clock_us+=n*1000;}
int vm_pi_log(const char *fmt,...){(void)fmt;return 0;}
int sdio_cmd52_read(uint32_t fn,uint32_t addr){
    (void)fn;(void)addr;return awake?CLK_HT_AVAIL:0;
}
int sdio_cmd52_write(uint32_t fn,uint32_t addr,uint8_t v){
    (void)fn;(void)addr;(void)v;return 0;
}
int sdio_cmd53_write(uint32_t fn,uint32_t addr,const void *p,uint32_t n,int bm,int inc){
    (void)addr;(void)bm;(void)inc;
    if(fn==SDIO_FN_WLAN) {
        const uint8_t *b=p;
        assert(n>=64);
        sent_cmd=get_le32(b+12);
        sent_id=(uint16_t)(get_le32(b+20)>>16);
        write_calls++;
    }
    return 0;
}
static void prepare_response(uint16_t id,int32_t val){
    memset(response,0,sizeof(response));
    put_le16(response,32);put_le16(response+2,~32);
    response[5]=0;response[7]=12;response[9]=20;
    put_le32(response+20,(uint32_t)id<<16);
    put_le32(response+28,(uint32_t)val);
    inject=1;response_stage=0;
}
int sdio_cmd53_read(uint32_t fn,uint32_t addr,void *p,uint32_t n,int bm,int inc){
    (void)addr;(void)bm;(void)inc;
    assert(fn==SDIO_FN_WLAN);
    read_calls++;
    if(flood) {clock_us+=900; memset(p,1,n);return 0;}
    if(!inject){memset(p,0,n);return 0;}
    if(!response_stage){assert(n==4);memcpy(p,response,4);response_stage=1;}
    else{assert(n==64);memcpy(p,response+4,64);inject=0;response_stage=0;}
    return 0;
}
int main(void){
    wifi_state=WIFI_STATE_CONNECTED;strcpy(cur_ssid,"test");
    last_credit=20; tx_seq=0; rssi_reset();
    wifi_status_t st;
    for(int i=0;i<1000;i++) assert(!cyw43_status(&st)&&st.rssi==0);
    assert(!read_calls&&!write_calls&&!sleeps);
    cyw43_service();
    assert(rssi_pending&&write_calls==1&&sent_cmd==WLC_GET_RSSI);
    uint16_t first=sent_id;
    prepare_response(first,-62);
    cyw43_service();
    assert(!rssi_pending&&!cyw43_status(&st)&&st.rssi==-62);
    for(int i=0;i<1000;i++) assert(!cyw43_status(&st)&&st.rssi==-62);
    assert(write_calls==1&&!sleeps);
    /* Timeout is passive, keeps the previous measured value and never
       stalls the caller, even if the chipset never responds. */
    clock_us+=RSSI_INTERVAL_US;
    cyw43_service();assert(rssi_pending&&write_calls==2);
    clock_us+=RSSI_TIMEOUT_US;
    cyw43_service();assert(!rssi_pending&&write_calls==2);
    assert(!cyw43_status(&st)&&st.rssi==-62&&!sleeps);
    clock_us+=RSSI_INTERVAL_US;
    wlan_fc=1;cyw43_service();assert(write_calls==2);
    wlan_fc=0;last_credit=tx_seq;cyw43_service();assert(write_calls==2);
    last_credit=tx_seq+4;awake=0;cyw43_service();assert(write_calls==2);
    awake=1;clock_us+=RSSI_INTERVAL_US;
    cyw43_service();assert(rssi_pending&&write_calls==3);
    prepare_response(first,-12);cyw43_service();assert(rssi_pending&&cached_rssi==-62);
    prepare_response(sent_id,-54);cyw43_service();assert(!rssi_pending&&cached_rssi==-54);
    flood=1;unsigned old=read_calls;
    cyw43_service();assert(read_calls-old<=2);
    flood=0;wifi_state=WIFI_STATE_IDLE;cyw43_service();assert(!cyw43_status(&st)&&!st.rssi);
    puts("[MOCK] PASS cached STATUS (zero SDIO), async RSSI, response IDs, rate limit, missing response, flow control, asleep radio, bounded RX, link down");
}
