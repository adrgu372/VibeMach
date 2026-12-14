/* SPDX-License-Identifier: GPL-3.0-only
 * Insert and verify a single application in a fresh copy of the QEMU EXT4 disk.
 * Host-only tool; never run it on a mounted device.
 */
#include <ext2fs/ext2fs.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <com_err.h>
static void check(errcode_t rc, const char *what) {
 if (rc) { fprintf(stderr, "%s: %s (%ld)\n", what, error_message(rc), (long)rc); exit(1); }
}
int main(int argc, char **argv) {
 ext2_filsys fs; ext2_ino_t dir, ino, existing; struct ext2_inode inode;
 ext2_extent_handle_t eh; ext2_file_t file; struct stat st; FILE *src;
 unsigned char buf[16384], gotbuf[16384]; size_t n; unsigned got;
 if (argc != 3 || stat(argv[1], &st) || !S_ISREG(st.st_mode)) { fprintf(stderr, "usage: install-ext4 DISK_REGULAR_FILE DESKTOP_ELF\n"); return 2; }
 src = fopen(argv[2], "rb"); if (!src) return 2;
 initialize_ext2_error_table();
 check(ext2fs_open(argv[1], EXT2_FLAG_RW|EXT2_FLAG_64BITS, 0, 0, unix_io_manager, &fs), "open filesystem");
 check(ext2fs_read_bitmaps(fs), "bitmaps");
 check(ext2fs_namei(fs, EXT2_ROOT_INO, EXT2_ROOT_INO, "/bin", &dir), "find /bin");
 if (!ext2fs_namei(fs, EXT2_ROOT_INO, EXT2_ROOT_INO, "/bin/desktop", &existing)) { fprintf(stderr, "desktop already exists; use a fresh disk\n"); return 2; }
 check(ext2fs_new_inode(fs, dir, LINUX_S_IFREG|0755, NULL, &ino), "allocate inode");
 memset(&inode, 0, sizeof(inode)); inode.i_mode=LINUX_S_IFREG|0755; inode.i_links_count=1;
 inode.i_atime=inode.i_ctime=inode.i_mtime=(unsigned)time(NULL);
 if (ext2fs_has_feature_extents(fs->super)) { check(ext2fs_extent_open2(fs, ino, &inode, &eh), "extent init"); ext2fs_extent_free(eh); }
 check(ext2fs_write_new_inode(fs, ino, &inode), "write inode");
 ext2fs_inode_alloc_stats2(fs, ino, 1, 0);
 check(ext2fs_link(fs, dir, "desktop", ino, EXT2_FT_REG_FILE), "link /bin/desktop");
 check(ext2fs_file_open(fs, ino, EXT2_FILE_WRITE, &file), "file open");
 while ((n=fread(buf,1,sizeof(buf),src))) { check(ext2fs_file_write(file,buf,(unsigned)n,&got), "write ELF"); if(got!=n) return 1; }
 if(ferror(src)) return 1;
 check(ext2fs_file_close(file),"file close"); check(ext2fs_close(fs),"flush filesystem");
 rewind(src);
 check(ext2fs_open(argv[1], EXT2_FLAG_64BITS, 0,0,unix_io_manager,&fs),"reopen");
 check(ext2fs_namei(fs,EXT2_ROOT_INO,EXT2_ROOT_INO,"/bin/desktop",&ino),"readback inode");
 check(ext2fs_file_open(fs,ino,0,&file),"readback open");
 while((n=fread(buf,1,sizeof(buf),src))) {check(ext2fs_file_read(file,gotbuf,(unsigned)n,&got),"readback");if(got!=n||memcmp(buf,gotbuf,n))return 1;}
 check(ext2fs_file_read(file,gotbuf,1,&got),"readback EOF");if(got||ferror(src))return 1;
 check(ext2fs_file_close(file),"readback close");check(ext2fs_close(fs),"close readback");fclose(src);
 puts("PASS: /bin/desktop installed and verified byte-for-byte in EXT4");return 0;
}
