.section .rodata,"a"
.balign 8
.global worker_start,worker_end
worker_start:
.incbin "build/services-qemu/worker.elf"
worker_end:
.balign 8
.global ramfs_start,ramfs_end
ramfs_start:
#ifndef VM_INITRAMFS_IMAGE
#define VM_INITRAMFS_IMAGE "build/services-qemu/initramfs.vrf"
#endif
.incbin VM_INITRAMFS_IMAGE
ramfs_end:
