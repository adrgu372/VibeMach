// SPDX-License-Identifier: GPL-3.0-only
#define DESKTOP_TEST_MAIN legacy_main
#include "test-desktop.c"
int main(void){
    wifi_ok=1;
    window_t *w=&windows[NETWORK];
    w->w=600;w->h=540;
    net_metrics_t m=net_metrics(w);
    int top=TITLE_BAR_HEIGHT+12+m.rows;
    for(unsigned n=0;n<=VM_WIFI_EXT_MAX;n++){
        scan.count=n;wifi_drag=0;wifi_top=0;
        network_click(w,w->w-22,top+2);
        assert(wifi_drag==(n>4));
        wifi_motion(top+500);
        assert(wifi_top==(n>4?n-4:0));
        wifi_drag=0;
        if(!n)continue;
        network_click(w,24,top+(n>4?3:n-1)*m.row_h+2);
        assert(wifi_selected==(int)n-1);
        network_key(102);assert(!wifi_top&&wifi_selected==0);
        network_key(107);assert(wifi_selected==(int)n-1);
    }
    tray_open=TRAY_NETWORK;wifi_top=0;
    mx=TRAY_LEFT+TRAY_W-15;my=tray_y()+185;
    assert(tray_click()&&wifi_drag);
    wifi_motion(my+112);assert(wifi_top==60);
    tray_close();assert(!wifi_drag);
    assert(month_days(2024,2)==29&&month_days(2025,2)==28);
    int v[6]={2026,3,29,3,30,0};
    assert(!to_utc(v));
    v[1]=10;v[2]=25;assert(to_utc(v)==date_start(2026,10,25)+5400);
    for(uint64_t t=VM_YEAR0+43200;t<VM_YEAR_END-VM_DAY;t+=VM_DAY){
        split_date(clock_local(t),v);assert(to_utc(v)==t);
    }
    struct vm_udp_packet p={.port=123,.address=1,.length=48};
    query=p;query.bytes[40]=p.bytes[24]=23;
    p.bytes[0]=0x24;p.bytes[1]=2;p.bytes[32]=1;
    unsigned stamp=(unsigned)(date_start(2040,1,1)+VM_NTP_DELTA);
    for(int i=0;i<4;i++)p.bytes[40+i]=stamp>>(24-i*8);
    struct vm_time t={0};
    assert(ntp_reply(&p,200,&t)&&t.seconds==date_start(2040,1,1)&&t.nanoseconds==100000000);
    p.address++;assert(!ntp_reply(&p,0,&t));p.address--;
    p.bytes[24]++;assert(!ntp_reply(&p,0,&t));p.bytes[24]--;
    p.bytes[1]=0;assert(!ntp_reply(&p,0,&t));
    puts("PASS Wi-Fi 0..64, calendar, DST and SNTP");
}
