/* Native network utility. Wired IPv4 is real on the QEMU VirtIO NIC.
 * WLAN controls use bounded messages; no synthetic access points or connection. */
#include "wifi_abi.h"
static struct vm_net_info wired;
static struct vm_dhcp_info wired_dhcp;
static int dhcp_available,dhcp_ui_retry;
static uint64_t dhcp_refresh_at,dhcp_retry_until;
static char dhcp_message[64]="Select DHCP to request an address.";
static struct vm_wifi_status wlan;
static struct vm_wifi_scan scan;
static struct vm_wifi_join join;
static int wired_ok, wifi_ok, wifi_selected=-1, wifi_field;
static unsigned wifi_top;
static int wifi_password_visible;
static char wifi_message[96]="Refresh to inspect interfaces.";
#define LINK_PROBE_PORT 40555u
static long probe_handle=-1;
static uint64_t probe_deadline;
static struct vm_udp_packet probe_packet;
static int probe_sent;
static unsigned probe_polls;
static char probe_message[64]="Test local link (UDP echo)";
static uint64_t probe_now(void){struct vm_time t={0};if(vibe_clock_get(VM_CLOCK_MONOTONIC,&t))return 0;return t.seconds*1000000000ull+t.nanoseconds;}
static void probe_finish(const char *msg){if(probe_handle>=0){vibe_udp_close(probe_handle);probe_handle=-1;}cpstr(probe_message,sizeof(probe_message),msg);window_damage(NETWORK);}
static void probe_start(void){if(!wired_ok)return;if(probe_handle>=0)probe_finish("Restarting link test");probe_handle=vibe_udp_bind(0);if(probe_handle<0){probe_finish("UDP bind failed");return;}uint64_t t=probe_now();memset(&probe_packet,0,sizeof(probe_packet));probe_packet.address=wired.gateway;probe_packet.port=LINK_PROBE_PORT;probe_packet.length=16;memcpy(probe_packet.bytes,"VIBEPING",8);memcpy(probe_packet.bytes+8,&t,8);probe_sent=0;probe_polls=0;probe_deadline=t+3000000000ull;cpstr(probe_message,sizeof(probe_message),"Testing gateway echo...");window_damage(NETWORK);}
static void probe_poll(void){if(probe_handle<0)return;if(++probe_polls>2000||probe_now()>=probe_deadline){probe_finish("No echo (timeout)");return;}if(!probe_sent){long n=vibe_udp_send(probe_handle,&probe_packet);if(n==probe_packet.length)probe_sent=1;else if(n>=0||vibe_errno!=11){probe_finish("UDP send failed");return;}else return;}struct vm_udp_packet r;long n=vibe_udp_recv(probe_handle,&r);if(n<0){if(vibe_errno!=11)probe_finish("UDP receive failed");return;}if(n==probe_packet.length&&r.address==probe_packet.address&&r.port==probe_packet.port&&r.length==probe_packet.length&&!memcmp(r.bytes,probe_packet.bytes,r.length))probe_finish("PASS: gateway UDP echo");}
static void wifi_wipe(void){volatile char *p=join.passphrase;for(unsigned i=0;i<sizeof(join.passphrase);i++)p[i]=0;wifi_password_visible=0;}
#ifdef VM_PI_DESKTOP
#define VM_NET_NAME "IPv4 / WLAN"
#else
#define VM_NET_NAME "Wired / VirtIO Ethernet"
#endif
static int wifi_signal_bars(int rssi){return rssi<0?clamp((rssi+100)/13,0,4):0;}
static void network_visible_damage(void){
 if(windows[NETWORK].active&&!windows[NETWORK].minimized)window_damage(NETWORK);
 if(tray_open==TRAY_NETWORK)tray_damage();
}
static void network_icon_damage(void){add_damage(TRAY_X-4,DOCK_Y+3,34,34);}
static void wifi_apply_status(const struct vm_wifi_status *next_wifi){
 if(next_wifi->state<VM_WIFI_IDLE||next_wifi->state>VM_WIFI_CONNECTED)return;
 if(!wifi_ok||memcmp(&wlan,next_wifi,sizeof(wlan))){
     int connection_changed=!wifi_ok||wlan.state!=next_wifi->state||
         wlan.address!=next_wifi->address||memcmp(wlan.ssid,next_wifi->ssid,sizeof(wlan.ssid));
     int bars_changed=wifi_signal_bars(wlan.rssi)!=wifi_signal_bars(next_wifi->rssi);
     wlan=*next_wifi;wifi_ok=1;
     if(connection_changed)network_visible_damage();
     if(connection_changed||bars_changed)network_icon_damage();
 }
}
static void wired_refresh(void){
 struct vm_net_info next={0};struct vm_dhcp_info d={0};int nic=!vibe_net_info(&next),available=nic&&!vibe_dhcp_info(&d);int online=nic&&next.address!=0;
 if(online!=wired_ok||available!=dhcp_available||memcmp(&next,&wired,sizeof(next))||memcmp(&d,&wired_dhcp,sizeof(d))){
     int online_changed=online!=wired_ok;
     int tray_changed=online_changed||available!=dhcp_available||next.address!=wired.address||
         d.state!=wired_dhcp.state||d.mode!=wired_dhcp.mode;
     wired=next;wired_ok=online;wired_dhcp=d;dhcp_available=available;
     if(windows[NETWORK].active&&!windows[NETWORK].minimized)window_damage(NETWORK);
     if(tray_changed&&tray_open==TRAY_NETWORK)tray_damage();
     if(online_changed)network_icon_damage();
 }
 if(!wired_ok&&probe_handle>=0)probe_finish("Interface unavailable");
#ifdef VM_PI_DESKTOP
 struct vm_wifi_status next_wifi={0};long rc=desktop_native(VM_SYS_WIFI_STATUS,(uintptr_t)&next_wifi,0,0);
 if(!rc)wifi_apply_status(&next_wifi);
#endif
}
static void dhcp_ui_start(void){if(!dhcp_available)return;if(probe_handle>=0)probe_finish("Link test cancelled");int r=vibe_dhcp_start();if(r==0){dhcp_ui_retry=0;cpstr(dhcp_message,sizeof(dhcp_message),"Requesting DHCP lease...");}else if(vibe_errno==11){dhcp_ui_retry=1;dhcp_retry_until=probe_now()+2000000000ull;cpstr(dhcp_message,sizeof(dhcp_message),"Waiting for entropy...");}else{dhcp_ui_retry=0;vibe_snprintf(dhcp_message,sizeof(dhcp_message),"DHCP start failed (%d)",vibe_errno);}wired_refresh();window_damage(NETWORK);}
static void dhcp_ui_static(void){dhcp_ui_retry=0;if(!dhcp_available)return;if(probe_handle>=0)probe_finish("Link test cancelled");if(vibe_dhcp_static())vibe_snprintf(dhcp_message,sizeof(dhcp_message),"Static restore failed (%d)",vibe_errno);else cpstr(dhcp_message,sizeof(dhcp_message),"Static QEMU NAT restored.");wired_refresh();window_damage(NETWORK);}
static void dhcp_ui_poll(void){uint64_t t=probe_now();if(t<dhcp_refresh_at)return;dhcp_refresh_at=t+250000000ull;if(dhcp_ui_retry){int r=vibe_dhcp_start();if(!r){dhcp_ui_retry=0;cpstr(dhcp_message,sizeof(dhcp_message),"Requesting DHCP lease...");}else if(vibe_errno!=11||t>=dhcp_retry_until){dhcp_ui_retry=0;vibe_snprintf(dhcp_message,sizeof(dhcp_message),"DHCP start failed (%d)",vibe_errno);}window_damage(NETWORK);}wired_refresh();}
static void wifi_status_refresh(void){
 wired_refresh();
 memset(&wlan,0,sizeof(wlan));long rc=desktop_native(VM_SYS_WIFI_STATUS,(uintptr_t)&wlan,0,0);
 wlan.ssid[32]=0;wifi_ok=rc==0&&wlan.state>=VM_WIFI_IDLE&&wlan.state<=VM_WIFI_CONNECTED;
 if(!wifi_ok){memset(&scan,0,sizeof(scan));wifi_selected=-1;wifi_top=0;wifi_wipe();cpstr(wifi_message,sizeof(wifi_message),"Wi-Fi hardware unavailable on this kernel.");}
 window_damage(NETWORK);dock_damage();
}
static void wifi_scan_now(void){if(!wifi_ok)return;memset(&scan,0,sizeof(scan));wifi_selected=-1;wifi_top=0;long r=desktop_native(VM_SYS_WIFI_SCAN,(uintptr_t)&scan,0,0);if(r<0||scan.count>VM_WIFI_SCAN_MAX){memset(&scan,0,sizeof(scan));vibe_snprintf(wifi_message,sizeof(wifi_message),"Scan failed (%ld).",r);}else{for(unsigned i=0;i<scan.count;i++)scan.aps[i].ssid[32]=0;vibe_snprintf(wifi_message,sizeof(wifi_message),"Scan complete: %u access points.",scan.count);}window_damage(NETWORK);}
static void wifi_choose(unsigned i){if(i>=scan.count)return;wifi_selected=(int)i;if(i<wifi_top)wifi_top=i;if(i>=wifi_top+4)wifi_top=i-3;cpstr(join.ssid,sizeof(join.ssid),scan.aps[i].ssid);wifi_wipe();wifi_field=1;window_damage(NETWORK);}
static void wifi_connect_now(void){if(!wifi_ok)return;size_t n=strlen(join.ssid),p=strlen(join.passphrase);if(!n||n>32||(p&&p<8)||p>64){cpstr(wifi_message,sizeof(wifi_message),"SSID 1-32 bytes; WPA2 password 8-64 bytes.");window_damage(NETWORK);return;}long r=desktop_native(VM_SYS_WIFI_CONNECT,(uintptr_t)&join,0,0);wifi_wipe();wifi_status_refresh();if(r<0)vibe_snprintf(wifi_message,sizeof(wifi_message),"Connect failed (%ld).",r);else cpstr(wifi_message,sizeof(wifi_message),wlan.state==VM_WIFI_CONNECTED?"Associated. Check IPv4 address.":"Request accepted; check status.");window_damage(NETWORK);}
static void wifi_disconnect_now(void){if(!wifi_ok)return;long r=desktop_native(VM_SYS_WIFI_DISCONNECT,0,0,0);wifi_wipe();wifi_status_refresh();vibe_snprintf(wifi_message,sizeof(wifi_message),r<0?"Disconnect failed (%ld).":"Disconnected.",r);window_damage(NETWORK);}
static void ipv4_text(char *s,unsigned size,uint32_t ip){vibe_snprintf(s,size,"%u.%u.%u.%u",ip>>24,(ip>>16)&255u,(ip>>8)&255u,ip&255u);}
static void wifi_button(int x,int y,int w,const char *s,int enabled){if(enabled)button(x,y,w,s,0);else{roundrect(x,y,w,24,3,LINE,255);center(x,y+3,w,s,MUTED);}}
typedef struct {int ipv4,status,sep,wifi_title,wifi_state,wifi_buttons,rows,row_h,ssid_label,ssid_box,pass_label,pass_box,connect,message;} net_metrics_t;
static net_metrics_t net_metrics(window_t *w){
 int comp=(w->h-TITLE_BAR_HEIGHT-2)<420;
 net_metrics_t m;
 m.ipv4=comp?46:53;m.status=comp?64:74;m.sep=comp?86:101;
 m.wifi_title=comp?96:112;m.wifi_state=comp?116:134;m.wifi_buttons=comp?138:162;
 m.rows=comp?166:196;m.row_h=comp?19:23;
 m.ssid_label=comp?250:298;m.ssid_box=m.ssid_label-6;
 m.pass_label=comp?278:330;m.pass_box=m.pass_label-6;
 m.connect=comp?304:362;m.message=comp?334:398;
 return m;
}
static void draw_network(window_t *w){int x=w->x+12,y=w->y+TITLE_BAR_HEIGHT+12;char s[112],ip[24],pw[65];net_metrics_t m=net_metrics(w);text(x,y,"NETWORK CONNECTIONS",MUTED,0);button(x+w->w-106,y-4,78,"Refresh",0);wifi_button(x+w->w-214,y-4,100,"Test link",wired_ok);text(x,y+31,VM_NET_NAME,INK,0);wifi_button(x+w->w-190,y+25,78,"DHCP",dhcp_available);wifi_button(x+w->w-106,y+25,78,"Static",dhcp_available);if(wired_ok){ipv4_text(ip,sizeof(ip),wired.address);vibe_snprintf(s,sizeof(s),"IPv4: %s   (%s)",ip,wired_dhcp.mode==VM_NET_DHCP?"DHCP lease":"static");text(x,y+m.ipv4,s,INK,0);}else text(x,y+m.ipv4,dhcp_available?"IPv4 not configured.":"No Ethernet interface detected.",MUTED,0);
 if(dhcp_available&&(wired_dhcp.state==VM_DHCP_DISCOVER||wired_dhcp.state==VM_DHCP_REQUEST))vibe_snprintf(s,sizeof(s),"DHCP: %s (attempt %u)",wired_dhcp.state==VM_DHCP_DISCOVER?"discover":"request",wired_dhcp.attempts);else if(dhcp_available&&wired_dhcp.state==VM_DHCP_FAILED)vibe_snprintf(s,sizeof(s),"DHCP failed (%d); previous mode retained if valid.",wired_dhcp.error);else if(dhcp_available&&wired_dhcp.state==VM_DHCP_EXPIRED)cpstr(s,sizeof(s),"DHCP lease expired. Request a new lease.");else if(wired_dhcp.mode==VM_NET_DHCP){ipv4_text(ip,sizeof(ip),wired_dhcp.dns);vibe_snprintf(s,sizeof(s),"DNS %s | lease %u s | %s",ip,wired_dhcp.lease_seconds,probe_message);}else if(wired_ok){ipv4_text(ip,sizeof(ip),wired.gateway);vibe_snprintf(s,sizeof(s),"Gateway: %s | %s",ip,dhcp_ui_retry?dhcp_message:probe_message);}else cpstr(s,sizeof(s),dhcp_message);text(x,y+m.status,s,MUTED,0);
 rect(x,y+m.sep,w->w-24,1,LINE);text(x,y+m.wifi_title,"Wireless / Wi-Fi",INK,0);if(wifi_ok){ipv4_text(ip,sizeof(ip),wlan.address);vibe_snprintf(s,sizeof(s),"%s  %s  %s",wlan.state==VM_WIFI_CONNECTED?"Associated":wlan.state==VM_WIFI_CONNECTING?"Connecting":"Disconnected",wlan.ssid,ip);text(x,y+m.wifi_state,s,MUTED,0);}else{text(x,y+m.wifi_state,"No WLAN driver exposed by this kernel.",MUTED,0);}
 wifi_button(x,y+m.wifi_buttons,88,"Scan",wifi_ok);wifi_button(x+96,y+m.wifi_buttons,112,"Disconnect",wifi_ok&&wlan.state==VM_WIFI_CONNECTED);
 int rows=4;for(int i=0;i<rows;i++){int yy=y+m.rows+i*m.row_h;unsigned ix=wifi_top+(unsigned)i;rect(x,yy,w->w-24,m.row_h-1,(int)ix==wifi_selected?SELECT:i&1?PAPER:WHITE);if(ix<scan.count){struct vm_wifi_ap *a=&scan.aps[ix];vibe_snprintf(s,sizeof(s),"%s  |  %d dBm  |  %s",a->ssid,(int)a->rssi,a->auth==0?"Open":a->auth==3?"WPA2":"Secured");text(x+5,yy+3,s,INK,0);}else if(!i)text(x+5,yy+3,wifi_ok?"Scan for nearby networks":"No access points (not scanned)",MUTED,0);}
 text(x,y+m.ssid_label,"SSID",MUTED,0);roundrect(x+74,y+m.ssid_box,w->w-100,26,3,wifi_field==0&&wifi_ok?SELECT:LINE,255);text(x+82,y+m.ssid_box+4,join.ssid,INK,0);text(x,y+m.pass_label,"Password",MUTED,0);roundrect(x+74,y+m.pass_box,w->w-100,26,3,wifi_field==1&&wifi_ok?SELECT:LINE,255);unsigned n=(unsigned)strlen(join.passphrase);for(unsigned i=0;i<n;i++)pw[i]='*';pw[n]=0;text(x+82,y+m.pass_box+4,pw,INK,1);
 wifi_button(x,y+m.connect,108,"Connect",wifi_ok);text(x,y+m.message,wifi_message,MUTED,0);
}
static void network_click(window_t *w,int xx,int yy){int x=w->x+12,y=w->y+TITLE_BAR_HEIGHT+12;net_metrics_t m=net_metrics(w);if(inside(xx,yy,x+w->w-106,y-4,78,24)){wifi_status_refresh();return;}if(inside(xx,yy,x+w->w-214,y-4,100,24)){probe_start();return;}if(inside(xx,yy,x+w->w-190,y+25,78,24)){dhcp_ui_start();return;}if(inside(xx,yy,x+w->w-106,y+25,78,24)){dhcp_ui_static();return;}if(!wifi_ok)return;if(inside(xx,yy,x,y+m.wifi_buttons,88,24)){wifi_scan_now();return;}if(inside(xx,yy,x+96,y+m.wifi_buttons,112,24)){wifi_disconnect_now();return;}if(inside(xx,yy,x,y+m.rows,w->w-24,4*m.row_h)){wifi_choose(wifi_top+(unsigned)((yy-y-m.rows)/m.row_h));return;}if(inside(xx,yy,x+74,y+m.ssid_box,w->w-100,26))wifi_field=0;else if(inside(xx,yy,x+74,y+m.pass_box,w->w-100,26))wifi_field=1;else if(inside(xx,yy,x,y+m.connect,108,24))wifi_connect_now();window_damage(NETWORK);}
static void network_key(unsigned code){if(!wifi_ok)return;if(code==15){wifi_field=!wifi_field;window_damage(NETWORK);return;}if(code==28||code==96){wifi_connect_now();return;}if(code==103&&wifi_selected>0){wifi_choose((unsigned)(wifi_selected-1));return;}if(code==108&&wifi_selected+1<(int)scan.count){wifi_choose((unsigned)(wifi_selected+1));return;}char *p=wifi_field?join.passphrase:join.ssid;unsigned n=(unsigned)strlen(p),cap=wifi_field?sizeof(join.passphrase):sizeof(join.ssid);if(code==14&&n)p[n-1]=0;else if(!keys.ctrl&&!keys.alt&&n+1<cap){char c=note_ascii(code,keys.shift,keys.caps);if(c>=32&&c<=126){p[n]=c;p[n+1]=0;}}window_damage(NETWORK);}
