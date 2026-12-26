#!/bin/bash
# SPDX-License-Identifier: GPL-3.0-only
# Replay the Pi EXT4 reader on Linux without writing to the device.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -d VibeMach-0.7-preview/VibeMach-0.6.1 ]]; then cd VibeMach-0.7-preview/VibeMach-0.6.1; fi
k=source/qemu/native/services-qemu
test -f "$k/storage.h" || { echo "Prepared 0.7 source required"; exit 1; }
dev=${1:-/dev/disk/by-uuid/76696265-0800-4000-8000-000000000001}
if [[ -b "$dev" ]]; then
    lsblk -no NAME,SIZE,FSTYPE,MOUNTPOINT "$dev"
    if findmnt -rn -S "$(readlink -f "$dev")" >/dev/null; then
        echo "Unmount the data volume first: udisksctl unmount -b $(readlink -f "$dev")"; exit 1
    fi
    [[ $(lsblk -bdno SIZE "$dev") == 134217728 ]] || { echo "Expected 128 MiB data partition"; exit 1; }
elif [[ ! -f "$dev" ]]; then echo "Missing data partition. Check lsblk -f"; exit 1; fi
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cat >"$tmp/check.c" <<'C'
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ext4ro.h"
static int traced(struct ex_fs *f,uint32_t ino,struct ex_inode *v){
    memset(v,0,sizeof *v);
    int rc=ex_inode_get(f,ino,v);
    if(rc)printf("inode=%u mode=%o flags=%#x bytes=%llu result=%d\n",
                 ino,v->mode,v->flags,(unsigned long long)v->size,rc);
    return rc;
}
#define ex_inode_get traced
#include "storage.h"
static struct storage s;
static struct vf_fs v;
static unsigned char data[134217728];
static int read_one(void *unused,uint64_t lba,unsigned char *out){
    if(lba>=sizeof data/512)return -5;
    memcpy(out,data+lba*512,512);return 0;
}
int main(void){
    if(fread(data,1,sizeof data,stdin)!=sizeof data){puts("Incomplete partition");return 1;}
    unsigned char *sb=data+1024;
    printf("EXT4 magic=%x state=%x compat=%x incompat=%x ro=%x\n",
           le16(sb+56),le16(sb+58),le32(sb+92),le32(sb+96),le32(sb+100));
    s.cache.dev=(struct blockdev){.sectors=sizeof data/512,.read_sector=read_one};
    int rc=storage_mount(&s,&v);
    printf("storage_mount=%d mounted=%u\n",rc,s.mounted);
    if(!rc)printf("ssh-authorized=%s test.wav=%s\n",
        vf_lookup(&v,"/disk/ssh-authorized")>=0?"present":"absent",
        vf_lookup(&v,"/disk/test.wav")>=0?"present":"absent");
    return rc!=0;
}
C
cc -std=gnu11 -O1 -I"$k" "$tmp/check.c" -o "$tmp/check"
if [[ -r "$dev" ]]; then "$tmp/check" < "$dev"
else sudo dd if="$dev" bs=1M count=128 status=none | "$tmp/check"; fi
