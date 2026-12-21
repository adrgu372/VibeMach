/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef VM_SUBSET_STDLIB_H
#define VM_SUBSET_STDLIB_H
#include <stddef.h>
void *bsearch(const void *,const void *,size_t,size_t,int (*)(const void *,const void *));
#endif
