/* Optional independent host read using libext2fs, not the VibeMach parser. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ext2fs/ext2fs.h>
int main(int argc,char **argv){assert(argc==2);ext2_filsys fs;assert(!ext2fs_open(argv[1],0,0,0,unix_io_manager,&fs));assert(!ext2fs_read_bitmaps(fs));ext2_ino_t ino;assert(!ext2fs_namei(fs,EXT2_ROOT_INO,EXT2_ROOT_INO,"/persist.txt",&ino));ext2_file_t f;assert(!ext2fs_file_open(fs,ino,0,&f));char b[64];unsigned n;assert(!ext2fs_file_read(f,b,sizeof(b),&n)&&n==64&&!memcmp(b,"PERSISTED",9));assert(!ext2fs_file_close(f));assert(!ext2fs_close(fs));puts("[HOST] PASS independent libext2fs read of persisted file and bitmaps (not fsck)");return 0;}
