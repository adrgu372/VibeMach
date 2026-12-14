#ifndef VIBEMACH_STORAGE_LIMITS_H
#define VIBEMACH_STORAGE_LIMITS_H

/* Maximum payload per legacy atomic create/replace or range transaction.
 * This is not a file-size limit. The current 4 KiB extent profile uses
 * logical blocks 0 through UINT32_MAX-1. */
#define VM_EXT4_MUTATION_LIMIT (256u * 1024u)
#define VM_EXT4_FILE_MAX (0xffffffffULL * 4096ULL)

#endif
