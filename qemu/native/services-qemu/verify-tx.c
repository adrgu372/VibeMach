/* Independent libext2fs read and allocation check, NOT a full e2fsck. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ext2fs/ext2fs.h>
int main(int argc,char **argv){assert(argc==2);ext2_filsys fs;assert(!ext2fs_open(argv[1],0,0,0,unix_io_manager,&fs));assert(!ext2fs_read_bitmaps(fs));assert(!ext2fs_bg_itable_unused(fs,0));assert(!(fs->super->s_feature_incompat&4));const char *name[]={"/new.txt","/empty","/second"},*text[]={"transaction OK\n","","abc"};for(unsigned k=0;k<3;k++){ext2_ino_t ino;struct ext2_inode v;ext2_file_t f;char b[128];unsigned n;assert(!ext2fs_namei(fs,2,2,name[k],&ino));assert(ext2fs_test_inode_bitmap2(fs->inode_map,ino));assert(!ext2fs_read_inode(fs,ino,&v)&&v.i_links_count==1&&v.i_size==strlen(text[k]));assert(!ext2fs_file_open(fs,ino,0,&f));assert(!ext2fs_file_read(f,b,sizeof(b),&n)&&n==strlen(text[k])&&!memcmp(b,text[k],n));assert(!ext2fs_file_close(f));}assert(!ext2fs_close(fs));puts("[HOST] PASS independent libext2fs names, inodes, bitmaps, data, clean flag and group descriptor");return 0;}
