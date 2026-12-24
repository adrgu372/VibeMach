#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include "wifi-usb/kernel/hal/pizero2w/usb/mouse_packet.h"
int main(void){
    uint8_t raw[8]={1,9,0xf7,0xff,0x66,0x55,0x44,0x33},out[4];
    assert(usb_mouse_normalize(raw,0,1,out)==0);
    assert(usb_mouse_normalize(raw,2,1,out)==0);
    assert(usb_mouse_normalize(raw,3,1,out)==3);
    assert(out[0]==1&&out[1]==9&&(int8_t)out[2]==-9&&out[3]==0);
    assert(usb_mouse_normalize(raw,4,1,out)==4&&(int8_t)out[3]==-1);
    assert(usb_mouse_normalize(raw,4,0,out)==4&&(int8_t)out[3]==-1);
    for(unsigned n=4;n<=8;n++){
        assert(usb_mouse_normalize(raw,n,1,out)==4&&(int8_t)out[3]==-1);
        assert(usb_mouse_normalize(raw,n,0,out)==4&&(int8_t)out[3]==-1);
        assert(out[1]==9&&out[2]==0xf7);
    }
    raw[0]=0xff;assert(usb_mouse_normalize(raw,3,1,out)==3&&out[0]==7);

    /* Standard HID mouse with wheel. */
    const uint8_t standard[]={
        0x05,0x01,0x09,0x02,0xa1,0x01,0x09,0x01,0xa1,0x00,
        0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,
        0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x01,0x75,0x05,0x81,0x03,
        0x05,0x01,0x09,0x30,0x09,0x31,0x09,0x38,0x15,0x81,0x25,0x7f,
        0x75,0x08,0x95,0x03,0x81,0x06,0xc0,0xc0 };
    usb_mouse_layout_t l;
    assert(usb_mouse_parse_layout(standard,sizeof(standard),&l));
    assert(l.report_id==0&&l.buttons_bit==0&&l.buttons_count==3);
    assert(l.x_bit==8&&l.x_bits==8&&l.x_signed&&l.y_bit==16&&l.wheel_bit==24&&l.wheel_signed);
    uint8_t d1[4]={5,7,250,1};
    assert(usb_mouse_normalize_layout(d1,4,&l,out)==4);
    assert(out[0]==5&&(int8_t)out[1]==7&&(int8_t)out[2]==-6&&(int8_t)out[3]==1);
    d1[3]=0xff;
    assert(usb_mouse_normalize_layout(d1,4,&l,out)==4&&(int8_t)out[3]==-1);

    /* Report ID 2 with 16-bit axes and wheel in byte 6; a trailing
     * consumer-control report ID 3 must not hide the mouse report. */
    const uint8_t with_id[]={
        0x05,0x01,0x09,0x02,0xa1,0x01,
        0x85,0x02,0x05,0x09,0x19,0x01,0x29,0x03,0x15,0x00,0x25,0x01,
        0x95,0x03,0x75,0x01,0x81,0x02,0x95,0x05,0x75,0x01,0x81,0x03,
        0x05,0x01,0x09,0x30,0x09,0x31,0x15,0x81,0x25,0x7f,0x75,0x10,0x95,0x02,0x81,0x06,
        0x09,0x38,0x75,0x08,0x95,0x01,0x81,0x06,
        0x05,0x0c,0x09,0xe0,0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x01,0x85,0x03,0x81,0x02,
        0xc0 };
    assert(usb_mouse_parse_layout(with_id,sizeof(with_id),&l));
    assert(l.report_id==2&&l.buttons_bit==0&&l.buttons_count==3);
    assert(l.x_bit==8&&l.x_bits==16&&l.x_signed&&l.y_bit==24&&l.y_bits==16);
    assert(l.wheel_bit==40&&l.wheel_bits==8&&l.wheel_signed);
    uint8_t d2[7]={2,1,0x02,0x00,0xfe,0xff,0x01};
    assert(usb_mouse_normalize_layout(d2,7,&l,out)==4);
    assert(out[0]==1&&(int8_t)out[1]==2&&(int8_t)out[2]==-2&&(int8_t)out[3]==1);
    /* Small 16-bit counts must not be shifted away; large ones clamp to 8-bit. */
    d2[2]=0x40;d2[3]=0x00;d2[4]=0xc0;d2[5]=0xff;
    assert(usb_mouse_normalize_layout(d2,7,&l,out)==4);
    assert((int8_t)out[1]==64&&(int8_t)out[2]==-64);
    d2[2]=0x34;d2[3]=0x02;d2[4]=0xcc;d2[5]=0xfd;
    assert(usb_mouse_normalize_layout(d2,7,&l,out)==4);
    assert((int8_t)out[1]==127&&(int8_t)out[2]==-127);
    d2[0]=3; assert(usb_mouse_normalize_layout(d2,7,&l,out)==0);
    d2[0]=2; d2[6]=0xff;
    assert(usb_mouse_normalize_layout(d2,7,&l,out)==4&&(int8_t)out[3]==-1);
    /* 12-bit X/Y packed after 4 button bits. */
    const uint8_t wide12[]={
        0x05,0x01,0x09,0x02,0xa1,0x01,0x05,0x09,0x19,0x01,0x29,0x04,0x15,0x00,0x25,0x01,
        0x95,0x04,0x75,0x01,0x81,0x02,0x05,0x01,0x09,0x30,0x09,0x31,0x16,0x01,0xf8,0x26,0xff,0x07,
        0x75,0x0c,0x95,0x02,0x81,0x06,0x09,0x38,0x15,0x81,0x25,0x7f,0x75,0x08,0x95,0x01,0x81,0x06,0xc0};
    assert(usb_mouse_parse_layout(wide12,sizeof(wide12),&l));
    assert(l.x_bit==4&&l.x_bits==12&&l.x_signed&&l.y_bit==16&&l.y_bits==12&&l.y_signed&&l.wheel_bit==28);
    uint8_t d3[5]={0x80,0x00,0xf0,0x1f,0x00}; /* x=+8, y=-16, wheel=+1 */
    assert(usb_mouse_normalize_layout(d3,5,&l,out)==4);
    assert((int8_t)out[1]==8&&(int8_t)out[2]==-16&&(int8_t)out[3]==1);

    puts("[HID] PASS wheel byte, report protocol descriptor layout, report IDs, 16-bit axes and multi-report selection");
    return 0;
}
