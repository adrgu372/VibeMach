#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include "wifi-usb/kernel/hal/pizero2w/usb/mouse_packet.h"
int main(void){
    uint8_t raw[8]={1,9,0xf7,0x77,0x66,0x55,0x44,0x33},out[4];
    assert(usb_mouse_normalize(raw,0,1,out)==0);
    assert(usb_mouse_normalize(raw,2,1,out)==0);
    assert(usb_mouse_normalize(raw,3,1,out)==3);
    assert(out[0]==1&&out[1]==9&&(int8_t)out[2]==-9&&out[3]==0);
    raw[3]=0xff;
    assert(usb_mouse_normalize(raw,4,1,out)==4&&(int8_t)out[3]==-1);
    assert(usb_mouse_normalize(raw,4,0,out)==3&&out[3]==0);
    for(unsigned n=5;n<=8;n++){
        assert(usb_mouse_normalize(raw,n,1,out)==3&&out[3]==0);
        assert(out[1]==9&&out[2]==0xf7);
    }
    raw[0]=0xff;assert(usb_mouse_normalize(raw,3,1,out)==3&&out[0]==7);
    puts("[HID] PASS real report length, short-report padding, signed movement, valid wheel, unverified/extended report wheel suppression");
}
