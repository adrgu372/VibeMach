#ifndef VIBEMACH_FILE_CALLS_H
#define VIBEMACH_FILE_CALLS_H

#include <stdint.h>

enum vm_file_call { VM_SYS_STAT = 80, VM_SYS_FSTAT = 81, VM_SYS_FDATASYNC = 82, VM_SYS_MOUNT_DISK = 83, VM_SYS_LINK = 84, VM_SYS_SYMLINK = 85, VM_SYS_READLINK = 86, VM_SYS_LSTAT = 87, VM_SYS_CHDIR = 88, VM_SYS_GETCWD = 89, VM_SYS_PTY_OPEN = 90, VM_SYS_SPAWN_PTY = 91, VM_SYS_ISATTY = 92, VM_SYS_TTY_GETSIZE = 93, VM_SYS_TTY_SETSIZE = 94 };
enum vm_mount_op { VM_DISK_UNMOUNT, VM_DISK_READ_ONLY, VM_DISK_READ_WRITE };
enum vm_open_flag { VM_O_READ = 1, VM_O_WRITE = 2, VM_O_APPEND = 4 };

struct vm_winsize { uint16_t rows, cols, xpixel, ypixel; };

struct vm_file_time {
    int64_t seconds;
    uint32_t nanoseconds, reserved;
};

struct vm_stat {
    uint64_t inode, size, blocks;
    uint32_t mode, links, uid, gid;
    struct vm_file_time atime, mtime, ctime;
};

#endif
