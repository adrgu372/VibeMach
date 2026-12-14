#ifndef VIBE_LAUNCH_H
#define VIBE_LAUNCH_H
#include <stdint.h>
#include <stddef.h>
#include "abi/process_calls.h"
struct vm_launch_data { unsigned argc, envc, flags; char argv[VM_ARG_MAX][VM_ARG_BYTES], envp[VM_ARG_MAX][VM_ARG_BYTES]; };
/* Build the conventional initial stack: argc, argv[], NULL, envp[], NULL,
 * AT_NULL/0, followed by strings. No auxv entries or dynamic loader yet.
 * Addresses are virtual, and the final SP is 16-byte aligned. */
static inline int vm_launch_stack(unsigned char *stack,size_t size,uint64_t top,
                                  const struct vm_launch_data *in,uint64_t *sp) {
    if(!stack||!in||!sp||in->argc>VM_ARG_MAX||in->envc>VM_ARG_MAX||top<size||(top&15))return -22;
    uint64_t args[VM_ARG_MAX],env[VM_ARG_MAX];size_t pos=size;
    for(unsigned group=0;group<2;group++){
        unsigned n=group?in->envc:in->argc;
        for(unsigned j=0;j<n;j++){
            const char *s=group?in->envp[j]:in->argv[j];size_t len=0;
            while(len<VM_ARG_BYTES&&s[len])len++;
            if(len==VM_ARG_BYTES||len+1>pos)return -7;
            pos-=len+1;for(size_t k=0;k<=len;k++)stack[pos+k]=(unsigned char)s[k];
            (group?env:args)[j]=top-size+pos;
        }
    }
    size_t words=1+in->argc+1+in->envc+1+2, bytes=words*sizeof(uint64_t);
    if(pos<bytes)return -7;pos=(pos-bytes)&~(size_t)15;
    /* stack backing is page-aligned in the kernel; use byte stores for host portability. */
    size_t off=pos;
    for(size_t j=0;j<words;j++){
        uint64_t v=0;
        if(!j)v=in->argc;else if(j<=in->argc)v=args[j-1];
        else if(j>in->argc+1&&j<=in->argc+1+in->envc)v=env[j-in->argc-2];
        for(unsigned k=0;k<8;k++)stack[off++]=(unsigned char)(v>>(k*8));
    }
    *sp=top-size+pos;return 0;
}
#endif
