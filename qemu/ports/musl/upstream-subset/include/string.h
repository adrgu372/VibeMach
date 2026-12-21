/* SPDX-License-Identifier: GPL-3.0-only
 * Minimal declarations for the locally built musl source subset, NOT the
 * upstream musl headers. Full build installs the genuine upstream headers. */
#ifndef VM_SUBSET_STRING_H
#define VM_SUBSET_STRING_H
#include <stddef.h>
size_t strlen(const char *);
int strcmp(const char *,const char *);
int strncmp(const char *,const char *,size_t);
int memcmp(const void *,const void *,size_t);
#endif
