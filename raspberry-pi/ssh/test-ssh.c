#include "sshd.c"
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
int pi_net_busy;
static int rng_fail, key_fail, seed_fail, listen_fail;
static int mock_link=1;static uint32_t mock_ip=0xc0a80123;
static uint8_t pipebuf[40000];static unsigned wr,rd;static uint64_t ticks;
uint64_t hal_timer_get_ticks(void){return ++ticks;}
uint32_t net_get_ip(void){return mock_ip;}
int cyw43_link_state(void){return mock_link?WIFI_STATE_CONNECTED:0;}
int tcp_send(tcp_socket_t s,const void *p,uint32_t n){(void)s;assert(wr+n<=sizeof(pipebuf));memcpy(pipebuf+wr,p,n);wr+=n;return (int)n;}
int tcp_recv(tcp_socket_t s,void *p,uint32_t n){(void)s;if(n>wr-rd)n=wr-rd;memcpy(p,pipebuf+rd,n);rd+=n;return (int)n;}
int ssh_random(void *p,unsigned n){if(rng_fail)return -1;memset(p,0x71,n);return 0;} /* test only */
void ssh_yield(void){} void ssh_log(const char *s){(void)s;}
int ssh_readfile(const char *p,uint8_t *b,unsigned n){if(!strcmp(p,AUTHFILE)){if(key_fail)return -1;static const char k[]="ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAECAwQFBgcICQoLDA0ODxAREhMUFRYXGBkaGxwdHh8g\n";assert(n>=sizeof(k)-1);memcpy(b,k,sizeof(k)-1);return sizeof(k)-1;}if(!strcmp(p,HOSTFILE)){if(seed_fail)return -1;assert(n>=32);memset(b,1,32);return 32;}return -1;}
int vibe_snprintf(char *b,size_t n,const char *f,...){va_list v;va_start(v,f);int rc=vsnprintf(b,n,f,v);va_end(v);return rc;}
int pi_command(const char *c,char *b,unsigned n,int r){(void)c;(void)b;(void)n;(void)r;return 0;}
int tcp_listen(uint16_t port){(void)port;return listen_fail?-1:1;} int tcp_accept(int s){(void)s;return -1;} void tcp_close(int s){(void)s;}
int main(void){assert(selftest());pi_net_busy=1;assert(pi_ssh_enable()==-1);pi_net_busy=0;mock_ip=0;assert(pi_ssh_enable()==-2);mock_ip=0xc0a80123;mock_link=0;assert(pi_ssh_enable()==-3);mock_link=1;key_fail=1;assert(pi_ssh_enable()==-5);key_fail=0;seed_fail=1;assert(pi_ssh_enable()==-6);seed_fail=0;rng_fail=1;assert(pi_ssh_enable()==-7);rng_fail=0;listen_fail=1;assert(pi_ssh_enable()==-8);listen_fail=0;assert(pi_ssh_enable()==0);assert(pi_ssh_state());pi_ssh_disable();assert(!pi_ssh_state());puts("SSH startup diagnostics PASS");stop_requested=link_lost=0;bound_ip=net_get_ip();sock=1;for(int i=0;i<64;i++)inkey[i]=outkey[i]=(uint8_t)(i+1);incrypt=outcrypt=1;out[5]=94;memcpy(out+6,"native",6);assert(send_packet(7));assert(packet()==94&&inlen==7&&!memcmp(incoming+6,"native",6));wr=rd=0;out[5]=94;assert(send_packet(1));pipebuf[wr-1]^=1;assert(packet()==-1);uint8_t seed[32]={1},sk[64],pk[32],sig[64];crypto_ed25519_key_pair(sk,pk,seed);crypto_ed25519_sign(sig,sk,(const uint8_t*)"hello",5);assert(!crypto_ed25519_check(sig,pk,(const uint8_t*)"hello",5));sig[0]^=1;assert(crypto_ed25519_check(sig,pk,(const uint8_t*)"hello",5));puts("SSH SHA256, Ed25519 sign/verify, encrypted packet roundtrip and tamper rejection PASS (host mocks)");return 0;}
