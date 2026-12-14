#include "lib.h"
#include "abi/file_calls.h"
#include "abi/storage_limits.h"
#include "abi/vm_calls.h"

static const char old_name[] = "/disk/vfs-test";
static const char new_name[] = "/disk/vfs-renamed";

static __attribute__((noreturn)) void fixture_fail(unsigned step) {
    print("[FILE-FIXTURE] FAIL step "); number(step); print("\n");
    exit((int)step);
}

void _start(void) {
    static const char original[] = "hello";
    if (call(52, (uintptr_t)old_name, (uintptr_t)original, sizeof(original) - 1)) fixture_fail(1);
    long fd = open(old_name, VM_O_READ | VM_O_WRITE);
    long append = open(old_name, VM_O_WRITE | VM_O_APPEND);
    if (fd < 0 || append < 0 || seek(fd, 2, 0) != 2 || write(fd, "XY", 2) != 2 ||
        seek(append, 0, 0) || write(append, "!", 1) != 1) fixture_fail(2);

    struct vm_stat before, after, path_info;
    if (call(VM_SYS_FSTAT, fd, (uintptr_t)&before, 0) ||
        before.size != 6 || before.mode != 0100644 || before.links != 1 ||
        before.uid || before.gid || before.mtime.seconds < 1704164645 ||
        before.mtime.nanoseconds || before.ctime.seconds != before.mtime.seconds) fixture_fail(3);
    if (call(57, (uintptr_t)old_name, (uintptr_t)new_name, 0) ||
        call(VM_SYS_STAT, (uintptr_t)old_name, (uintptr_t)&path_info, 0) != -2 ||
        call(VM_SYS_STAT, (uintptr_t)new_name, (uintptr_t)&path_info, 0) ||
        call(VM_SYS_FSTAT, fd, (uintptr_t)&after, 0) ||
        path_info.inode != before.inode || after.inode != before.inode || after.size != 6)
        fixture_fail(4);
    char bytes[8] = {0};
    if (seek(fd, 0, 0) || read(fd, bytes, 6) != 6 || !eq(bytes, "heXYo!")) fixture_fail(5);

    if (call(59, (uintptr_t)new_name, 3, 0) || read(fd, bytes, 1) ||
        write(fd, "?", 1) != 1 || fsync(fd) || call(VM_SYS_FDATASYNC, append, 0, 0) ||
        call(VM_SYS_FSTAT, fd, (uintptr_t)&after, 0) || after.size != 7 ||
        call(54, (uintptr_t)new_name, 0, 0) != -16 || close(fd) || close(append))
        fixture_fail(6);
    print("[EXT4] PASS writable descriptors, append, open rename, truncate, stat and sync\n");
    static const char sparse[] = "/disk/vfs-sparse";
    if (call(52, (uintptr_t)sparse, 0, 0) ||
        call(59, (uintptr_t)sparse, 65536, 0)) fixture_fail(7);
    fd = open(sparse, VM_O_READ | VM_O_WRITE);
    if (fd < 0 || call(VM_SYS_FSTAT, fd, (uintptr_t)&after, 0) ||
        after.size != 65536 || after.blocks || seek(fd, 61440, 0) != 61440 ||
        write(fd, "S", 1) != 1 || seek(fd, 61437, 0) != 61437 || read(fd, bytes, 5) != 5 ||
        bytes[0] || bytes[1] || bytes[2] || bytes[3] != 'S' || bytes[4] ||
        call(VM_SYS_FSTAT, fd, (uintptr_t)&after, 0) ||
        after.size != 65536 || after.blocks != 8 ||
        call(VM_SYS_MOUNT_DISK, VM_DISK_UNMOUNT, 0, 0) != -16 || close(fd)) fixture_fail(8);
    print("[EXT4] PASS sparse file with one allocated block\n");
    if (call(VM_SYS_MOUNT_DISK, VM_DISK_UNMOUNT, 0, 0) ||
        open(sparse, VM_O_READ) != -2 ||
        call(VM_SYS_MOUNT_DISK, VM_DISK_READ_ONLY, 0, 0) ||
        open(sparse, VM_O_WRITE) != -30 ||
        call(VM_SYS_STAT, (uintptr_t)sparse, (uintptr_t)&after, 0) ||
        after.size != 65536 || after.blocks != 8 ||
        call(VM_SYS_MOUNT_DISK, VM_DISK_READ_WRITE, 0, 0)) fixture_fail(9);
    fd = open(sparse, VM_O_WRITE);
    if (fd < 0 || call(VM_SYS_MOUNT_DISK, VM_DISK_READ_ONLY, 0, 0) ||
        write(fd, "X", 1) != -30 || close(fd) ||
        call(VM_SYS_MOUNT_DISK, VM_DISK_READ_WRITE, 0, 0)) fixture_fail(10);
    print("[EXT4] PASS mount, open-file unmount refusal and read-only remount\n");
    static const char large[] = "/disk/vfs-large";
    static const char fragmented[] = "/disk/vfs-fragmented";
    const unsigned size=VM_EXT4_MUTATION_LIMIT;
    _Static_assert(VM_EXT4_MUTATION_LIMIT == VM_ANON_PAGES * VM_ANON_PAGE_BYTES,
                   "fixture must exercise the complete native anonymous arena");
    unsigned char *data=(unsigned char *)(uintptr_t)VM_ANON_BASE;
    const unsigned prot=VM_PROT_READ|VM_PROT_WRITE;
    long rc=call(VM_SYS_MAP_ANON,(uintptr_t)data,size,prot);
    if(rc){print("[VM] mmap rc=");number(rc);print("\n");fixture_fail(11);}
    if(call(VM_SYS_MAP_ANON,(uintptr_t)data,size,prot)!=-17 ||
       call(VM_SYS_MAP_ANON,(uintptr_t)data,size+VM_ANON_PAGE_BYTES,prot)!=-22 ||
       call(VM_SYS_MAP_ANON,(uintptr_t)data+1,VM_ANON_PAGE_BYTES,prot)!=-22)
        fixture_fail(20);
    if(call(52,(uintptr_t)large,(uintptr_t)data,size+1)!=-22)fixture_fail(19);
    for(unsigned k=0;k<size;k++)data[k]=(unsigned char)(k%251);
    long nullfd=open("/dev/null",VM_O_READ|VM_O_WRITE);
    if(nullfd<0||call(VM_SYS_PROTECT,(uintptr_t)data,size,VM_PROT_READ)||
       read(nullfd,data,1)!=-14||write(nullfd,data,1)!=1||
       data[size-1]!=(size-1)%251||
       call(VM_SYS_PROTECT,(uintptr_t)data,size,prot)||read(nullfd,data,1)!=0)
        fixture_fail(21);
    if(call(52,(uintptr_t)large,(uintptr_t)data,size))fixture_fail(12);
    fd=open(large,VM_O_READ|VM_O_WRITE);
    if(fd<0||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=size||after.blocks!=size/512)fixture_fail(13);
    if(seek(fd,size-1,0)!=size-1||read(fd,bytes,1)!=1||(unsigned char)bytes[0]!=(size-1)%251||close(fd))fixture_fail(14);
    for(unsigned k=0;k<size;k++)data[k]=0;
    for(unsigned k=0;k<size/4096;k+=2)data[k*4096+17]=(unsigned char)(k+1);
    if(call(52,(uintptr_t)fragmented,(uintptr_t)data,size))fixture_fail(15);
    if(call(VM_SYS_UNMAP,(uintptr_t)data,size,0)||
       write(nullfd,data,1)!=-14||call(VM_SYS_UNMAP,(uintptr_t)data,size,0)!=-2||close(nullfd))
        fixture_fail(22);
    print("[VM] PASS native EL0 anonymous map, protect, unmap\n");
    fd=open(fragmented,VM_O_READ);
    if(fd<0||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=size||after.blocks!=33*8||
       seek(fd,62*4096+17,0)!=62*4096+17||read(fd,bytes,1)!=1||bytes[0]!=63||close(fd))fixture_fail(16);
    if(call(VM_SYS_MOUNT_DISK,VM_DISK_UNMOUNT,0,0)||call(VM_SYS_MOUNT_DISK,VM_DISK_READ_WRITE,0,0))fixture_fail(17);
    fd=open(fragmented,VM_O_READ);
    if(fd<0||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=size||after.blocks!=33*8||close(fd))fixture_fail(18);
    print("[EXT4] PASS 256 KiB dense and sparse external extent leaf\n");
    static const char stream[]="/disk/vfs-stream", huge[]="/disk/vfs-huge", duplicate[]="/disk/vfs-huge-copy";
    if(call(VM_SYS_MAP_ANON,(uintptr_t)data,size,prot)||call(52,(uintptr_t)stream,0,0))fixture_fail(23);
    fd=open(stream,VM_O_READ|VM_O_WRITE);
    if(fd<0)fixture_fail(24);
    for(unsigned chunk=0;chunk<5;chunk++){
        for(unsigned k=0;k<size;k++)data[k]=(unsigned char)((k+chunk)%251);
        if(write(fd,data,size)!=size)fixture_fail(25);
    }
    if(call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=5ull*size||
       seek(fd,5ull*size-1,0)!=5ull*size-1||read(fd,bytes,1)!=1||
       (unsigned char)bytes[0]!=(size+3)%251||close(fd)||call(VM_SYS_UNMAP,(uintptr_t)data,size,0))fixture_fail(26);
    print("[EXT4] PASS 1.25 MiB streamed file\n");
    if(call(52,(uintptr_t)huge,0,0)||call(59,(uintptr_t)huge,VM_EXT4_FILE_MAX,0))fixture_fail(27);
    fd=open(huge,VM_O_READ|VM_O_WRITE);
    const uint64_t high=(1ull<<32)+123;
    if(fd<0||seek(fd,high,0)!=(long)high||write(fd,"hello",5)!=5||
       seek(fd,-1,2)!=(long)(VM_EXT4_FILE_MAX-1)||write(fd,"Z",1)!=1||
       write(fd,"X",1)!=-27||seek(fd,1,1)!=-22||
       call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=VM_EXT4_FILE_MAX||after.blocks!=16||
       seek(fd,high-1,0)!=(long)(high-1)||read(fd,bytes,7)!=7||bytes[0]||bytes[1]!='h'||bytes[5]!='o'||bytes[6]||close(fd))fixture_fail(28);
    if(call(56,(uintptr_t)huge,(uintptr_t)duplicate,0))fixture_fail(29);
    fd=open(duplicate,VM_O_READ|VM_O_WRITE);
    if(fd<0||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=VM_EXT4_FILE_MAX||after.blocks!=16||
       seek(fd,-1,2)!=(long)(VM_EXT4_FILE_MAX-1)||read(fd,bytes,1)!=1||bytes[0]!='Z'||
       call(59,(uintptr_t)duplicate,high+2,0)||call(59,(uintptr_t)duplicate,high+5,0)||
       seek(fd,high,0)!=(long)high||read(fd,bytes,5)!=5||bytes[0]!='h'||bytes[1]!='e'||bytes[2]||bytes[3]||bytes[4]||
       close(fd)||call(54,(uintptr_t)duplicate,0,0))fixture_fail(30);
    if(call(VM_SYS_MOUNT_DISK,VM_DISK_UNMOUNT,0,0)||call(VM_SYS_MOUNT_DISK,VM_DISK_READ_WRITE,0,0))fixture_fail(31);
    fd=open(huge,VM_O_READ);
    if(fd<0||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=VM_EXT4_FILE_MAX||after.blocks!=16||
       seek(fd,-1,2)!=(long)(VM_EXT4_FILE_MAX-1)||read(fd,bytes,1)!=1||bytes[0]!='Z'||close(fd))fixture_fail(32);
    print("[EXT4] PASS 64-bit seek, maximum sparse size, copy and truncate\n");
    static const char tree[]="/disk/vfs-tree", alias[]="/disk/vfs-tree-alias";
    if(call(VM_SYS_MAP_ANON,(uintptr_t)data,size,prot)||call(52,(uintptr_t)tree,0,0))fixture_fail(33);
    fd=open(tree,VM_O_READ|VM_O_WRITE);if(fd<0)fixture_fail(34);
    for(unsigned chunk=0;chunk<28;chunk++){
        for(unsigned k=0;k<size;k++)data[k]=0;
        for(unsigned k=0;k<32;k++)data[2*k*4096+17]=(unsigned char)((chunk*32+k)%251+1);
        if(write(fd,data,size)!=size)fixture_fail(35);
    }
    uint64_t deep_size=28ull*size;
    if(call(VM_SYS_UNMAP,(uintptr_t)data,size,0)||call(VM_SYS_LINK,(uintptr_t)tree,(uintptr_t)alias,0)||
       call(VM_SYS_FSTAT,fd,(uintptr_t)&before,0)||before.size!=deep_size||before.links!=2)fixture_fail(36);
    append=open(alias,VM_O_READ|VM_O_WRITE|VM_O_APPEND);
    if(append<0||write(append,"Z",1)!=1||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.inode!=before.inode||after.size!=deep_size+1||
       call(59,(uintptr_t)alias,deep_size,0)||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.size!=deep_size)fixture_fail(37);
    if(call(54,(uintptr_t)tree,0,0)||call(VM_SYS_STAT,(uintptr_t)tree,(uintptr_t)&path_info,0)!=-2||
       call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.inode!=before.inode||after.links!=1||
       seek(fd,2ull*895*4096+17,0)!=(long)(2ull*895*4096+17)||read(fd,bytes,1)!=1||(unsigned char)bytes[0]!=895%251+1||
       call(54,(uintptr_t)alias,0,0)!=-16)fixture_fail(38);
    if(call(VM_SYS_LINK,(uintptr_t)alias,(uintptr_t)tree,0)||call(VM_SYS_FSTAT,fd,(uintptr_t)&after,0)||after.links!=2||close(fd)||close(append))fixture_fail(39);
    print("[EXT4] PASS depth-2 extent tree and hard-link descriptor aliases\n");
    exit(0);
}
