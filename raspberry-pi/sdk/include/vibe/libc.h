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
/* Native ABI v1. Prefixed wrappers avoid claiming a complete POSIX libc.
 * errno is process-local, not thread-local, for the current single-threaded
 * native ELF userspace. Raw syscalls return negative error numbers. */
#define VIBE_SDK_ABI 1u
extern int vibe_errno;
long vibe_open(const char *, unsigned);
long vibe_close(unsigned);
long vibe_read(unsigned, void *, size_t);
long vibe_write(unsigned, const void *, size_t);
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
int vibe_input_info(struct vm_input_info *);
int vibe_input_read(struct vm_input_event *);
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
int vibe_net_info(struct vm_net_info *);
long vibe_udp_bind(unsigned);
long vibe_udp_send(long,const struct vm_udp_packet *);
long vibe_udp_recv(long,struct vm_udp_packet *);
int vibe_udp_close(long);
int vibe_clock_get(unsigned,struct vm_time *);
int vibe_nanosleep(uint64_t);
size_t strlen(const char *);
int strcmp(const char *,const char *);
void *memcpy(void *,const void *,size_t);
void *memmove(void *,const void *,size_t);
void *memset(void *,int,size_t);
int memcmp(const void *,const void *,size_t);
#endif
