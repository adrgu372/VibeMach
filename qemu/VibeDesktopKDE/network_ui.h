/* Native network utility. Wired IPv4 is real on the QEMU VirtIO NIC.
 * WLAN controls use bounded messages; no synthetic access points or connection. */
#include "wifi_abi.h"
static struct vm_net_info wired;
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
static void wifi_status_refresh(void){
 memset(&wired,0,sizeof(wired)); wired_ok=!vibe_net_info(&wired);if(!wired_ok&&probe_handle>=0)probe_finish("Interface unavailable");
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
static void wifi_button(int x,int y,int w,const char *s,int enabled){if(enabled)button(x,y,w,s,0);else{roundrect(x,y,w,24,3,C(0xe4e8ec),255);center(x,y+3,w,s,C(0x9ca5af));}}
static void draw_network(window_t *w){int x=w->x+12,y=w->y+TITLE_BAR_HEIGHT+12;char s[112],ip[24],pw[65];text(x,y,"NETWORK CONNECTIONS",MUTED,0);button(x+w->w-106,y-4,78,"Refresh",0);wifi_button(x+w->w-214,y-4,100,"Test link",wired_ok);text(x,y+31,"Wired / VirtIO Ethernet",INK,0);if(wired_ok){ipv4_text(ip,sizeof(ip),wired.address);vibe_snprintf(s,sizeof(s),"IPv4: %s   (static configuration)",ip);text(x,y+53,s,INK,0);ipv4_text(ip,sizeof(ip),wired.gateway);vibe_snprintf(s,sizeof(s),"Gateway: %s  |  %s",ip,probe_message);text(x,y+74,s,MUTED,0);}else text(x,y+53,"No Ethernet interface detected.",MUTED,0);
 rect(x,y+101,w->w-24,1,LINE);text(x,y+112,"Wireless / Wi-Fi",INK,0);if(wifi_ok){ipv4_text(ip,sizeof(ip),wlan.address);vibe_snprintf(s,sizeof(s),"%s  %s  %s",wlan.state==VM_WIFI_CONNECTED?"Associated":wlan.state==VM_WIFI_CONNECTING?"Connecting":"Disconnected",wlan.ssid,ip);text(x,y+134,s,MUTED,0);}else{text(x,y+134,"No WLAN driver exposed by this kernel.",MUTED,0);}
 wifi_button(x,y+162,88,"Scan",wifi_ok);wifi_button(x+96,y+162,112,"Disconnect",wifi_ok&&wlan.state==VM_WIFI_CONNECTED);
 int rows=4;for(int i=0;i<rows;i++){int yy=y+196+i*23;unsigned ix=wifi_top+(unsigned)i;rect(x,yy,w->w-24,22,(int)ix==wifi_selected?C(0xc9e5ff):i&1?C(0xf4f7f9):WHITE);if(ix<scan.count){struct vm_wifi_ap *a=&scan.aps[ix];vibe_snprintf(s,sizeof(s),"%s  |  %d dBm  |  %s",a->ssid,(int)a->rssi,a->auth==0?"Open":a->auth==3?"WPA2":"Secured");text(x+5,yy+3,s,INK,0);}else if(!i)text(x+5,yy+3,wifi_ok?"Scan for nearby networks":"No access points (not scanned)",MUTED,0);}
 text(x,y+298,"SSID",MUTED,0);roundrect(x+74,y+292,w->w-100,26,3,wifi_field==0&&wifi_ok?C(0xd0e7fd):LINE,255);text(x+82,y+296,join.ssid,INK,0);text(x,y+330,"Password",MUTED,0);roundrect(x+74,y+324,w->w-100,26,3,wifi_field==1&&wifi_ok?C(0xd0e7fd):LINE,255);unsigned n=(unsigned)strlen(join.passphrase);for(unsigned i=0;i<n;i++)pw[i]='*';pw[n]=0;text(x+82,y+328,pw,INK,1);
 wifi_button(x,y+362,108,"Connect",wifi_ok);text(x,y+398,wifi_message,MUTED,0);
}
static void network_click(window_t *w,int xx,int yy){int x=w->x+12,y=w->y+TITLE_BAR_HEIGHT+12;if(inside(xx,yy,x+w->w-106,y-4,78,24)){wifi_status_refresh();return;}if(inside(xx,yy,x+w->w-214,y-4,100,24)){probe_start();return;}if(!wifi_ok)return;if(inside(xx,yy,x,y+162,88,24)){wifi_scan_now();return;}if(inside(xx,yy,x+96,y+162,112,24)){wifi_disconnect_now();return;}if(inside(xx,yy,x,y+196,w->w-24,4*23)){wifi_choose(wifi_top+(unsigned)((yy-y-196)/23));return;}if(inside(xx,yy,x+74,y+292,w->w-100,26))wifi_field=0;else if(inside(xx,yy,x+74,y+324,w->w-100,26))wifi_field=1;else if(inside(xx,yy,x,y+362,108,24))wifi_connect_now();window_damage(NETWORK);}
static void network_key(unsigned code){if(!wifi_ok)return;if(code==15){wifi_field=!wifi_field;window_damage(NETWORK);return;}if(code==28||code==96){wifi_connect_now();return;}if(code==103&&wifi_selected>0){wifi_choose((unsigned)(wifi_selected-1));return;}if(code==108&&wifi_selected+1<(int)scan.count){wifi_choose((unsigned)(wifi_selected+1));return;}char *p=wifi_field?join.passphrase:join.ssid;unsigned n=(unsigned)strlen(p),cap=wifi_field?sizeof(join.passphrase):sizeof(join.ssid);if(code==14&&n)p[n-1]=0;else if(!keys.ctrl&&!keys.alt&&n+1<cap){char c=note_ascii(code,keys.shift,keys.caps);if(c>=32&&c<=126){p[n]=c;p[n+1]=0;}}window_damage(NETWORK);}
