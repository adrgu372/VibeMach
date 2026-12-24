#ifndef VIBE_LIBC_H
#define VIBE_LIBC_H
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>
#include "abi/process_calls.h"
#include "abi/vm_calls.h"
#include "abi/vm_time.h"
#include "abi/network_calls.h"
#include "abi/display_calls.h"
#include "abi/task_control.h"
#include "abi/file_calls.h"
#include "abi/port_calls.h"
#include "abi/wifi_calls.h"
/* Native ABI v1. Prefixed wrappers avoid claiming a complete POSIX libc.
 * errno is process-local, not thread-local, for the current single-threaded
 * native ELF userspace. Raw syscalls return negative error numbers. */
#define VIBE_SDK_ABI 1u
extern int vibe_errno;
long vibe_open(const char *, unsigned);
long vibe_open_flags(const char *, unsigned, unsigned);
int vibe_chmod(const char *, unsigned);
int vibe_rename(const char *, const char *);
int vibe_ftruncate(unsigned, uint64_t);
long vibe_close(unsigned);
long vibe_read(unsigned, void *, size_t);
long vibe_write(unsigned, const void *, size_t);
long vibe_readdir(unsigned, char *, size_t);
int vibe_create(const char *, const void *, size_t);
int vibe_replace_file(const char *, const void *, size_t);
int64_t vibe_lseek(unsigned, int64_t, unsigned);
int vibe_stat(const char *, struct vm_stat *);
int vibe_lstat(const char *, struct vm_stat *);
int vibe_fstat(unsigned, struct vm_stat *);
int vibe_chdir(const char *);
char *vibe_getcwd(char *, size_t);
int vibe_symlink(const char *, const char *);
long vibe_readlink(const char *, char *, size_t);
int vibe_unlink(const char *);
int vibe_mkdir(const char *);
int vibe_rmdir(const char *);
int vibe_pty_open(unsigned fds[2]);
int vibe_isatty(unsigned);
int vibe_tty_getsize(unsigned, struct vm_winsize *);
int vibe_tty_setsize(unsigned, const struct vm_winsize *);
long vibe_spawn_pty(const char *, unsigned);
long vibe_wait(long);
long vibe_wait_nohang(long);
long vibe_port_create(void);
int vibe_port_send(long port, uint64_t value);
int vibe_port_receive(long port, uint64_t *value, unsigned timeout_ticks);
int vibe_port_destroy(long port);
long vibe_port_copy_send(long port, long child);
long vibe_port_dead_name(void);
void vibe_exit(int) __attribute__((noreturn));
/* Startup, allocator and terminal additions. Legacy entry points remain valid. */
extern char **vibe_environ;
char *vibe_getenv(const char *);
long vibe_spawn(const char *, char *const [], char *const []);
long vibe_spawn_terminal(const char *, char *const [], char *const [], unsigned);
long vibe_spawn_suspended(const char *,char *const [],char *const []);
int vibe_child_control(long,unsigned);
int vibe_share_child(long,const struct vm_share *);
int vibe_display_open(struct vm_display_info *);
int vibe_display_blit(const struct vm_display_blit *);
int vibe_display_present(void);
int vibe_display_close(void);
/* width/height 0 keep the current mode; fps 0 selects VSync/default timing.
 * Returns -95 when the display backend is fixed (QEMU VirtIO). */
int vibe_display_configure(unsigned width, unsigned height, unsigned fps);
int vibe_input_info(struct vm_input_info *);
int vibe_input_read(struct vm_input_event *);
long vibe_clipboard_set(const void *, size_t);
long vibe_clipboard_get(void *, size_t);
void *vibe_map_any(size_t);
int vibe_unmap(void *,size_t);
void *vibe_malloc(size_t);
void *vibe_calloc(size_t,size_t);
void *vibe_realloc(void *,size_t);
void vibe_free(void *);
int vibe_vsnprintf(char *,size_t,const char *,va_list);
int vibe_snprintf(char *,size_t,const char *,...);
int vibe_printf(const char *,...);
int vibe_tcgetattr(unsigned,struct vm_termios *);
int vibe_tcsetattr(unsigned,const struct vm_termios *);
int vibe_restrict(unsigned);
unsigned vibe_caps(void);
long vibe_getrandom(void *,size_t);
int vibe_wifi_status(struct vm_wifi_status *);
int vibe_wifi_scan(struct vm_wifi_scan *);
int vibe_wifi_join(const struct vm_wifi_join *);
int vibe_wifi_leave(void);
int vibe_net_info(struct vm_net_info *);
long vibe_udp_bind(unsigned);
long vibe_udp_send(long,const struct vm_udp_packet *);
long vibe_udp_recv(long,struct vm_udp_packet *);
int vibe_udp_close(long);
/* Nonblocking native TCP handles; status 0=connecting, 1=connected. */
long vibe_tcp_connect(uint32_t,unsigned);
int vibe_tcp_status(long);
long vibe_tcp_write(long,const void *,size_t);
long vibe_tcp_read(long,void *,size_t);
int vibe_tcp_close(long);
long vibe_tcp_listen(unsigned);
long vibe_tcp_accept(long);
int vibe_tcp_drain(long);
int vibe_dhcp_start(void);
int vibe_dhcp_static(void);
int vibe_dhcp_info(struct vm_dhcp_info *);
int vibe_net_stats(struct vm_net_stats *);
int vibe_clock_get(unsigned,struct vm_time *);
int vibe_nanosleep(uint64_t);
size_t strlen(const char *);
size_t strnlen(const char *,size_t);
char *strcpy(char *,const char *);
char *strchr(const char *,int);
char *strrchr(const char *,int);
int strncmp(const char *,const char *,size_t);
int strcmp(const char *,const char *);
void *memcpy(void *,const void *,size_t);
void *memmove(void *,const void *,size_t);
void *memset(void *,int,size_t);
int memcmp(const void *,const void *,size_t);
#endif
