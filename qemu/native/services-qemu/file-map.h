/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_FILE_MAP_H
#define VM_FILE_MAP_H
#include "vm_pages.h"
#include "abi/socket_calls.h"
/* We explicitly support private snapshots, not demand-paged live inode
 * mappings; the final partial page is zero-filled, whole pages beyond EOF
 * are rejected instead of approximating SIGBUS. */
static inline int file_map_range(uint64_t size,const struct vm_mem_map *r){
    if(!r->length||r->length%VP_SIZE||r->offset%VP_SIZE||!vp_map_perm(r->protection))return -22;
    if(r->length>(uint64_t)VM_ANON_EXT_PAGES*VP_SIZE)return -12;
    if(r->offset>=size)return -22;
    uint64_t avail=size-r->offset;
    if(r->length>avail&&r->length-avail>=VP_SIZE)return -22;
    return 0;
}
#endif
