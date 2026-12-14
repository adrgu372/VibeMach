#define main prior_tree_wide_main
#include "verify-tree-wide.c"
#undef main
static void link_bytes(ext2_filsys fs,const char *name,const char *target){ext2_ino_t n;struct ext2_inode r;assert(!ext2fs_namei(fs,2,2,name,&n)&&!ext2fs_read_inode(fs,n,&r));assert((r.i_mode&0xf000)==0xa000&&r.i_links_count==1&&!r.i_blocks&&r.i_size==strlen(target)&&!memcmp(r.i_block,target,r.i_size));}
int main(int argc,char **argv){assert(argc==4);uint64_t bb,bi,b,i;ext2_filsys fs=load(argv[1],&bb,&bi);assert(!ext2fs_close(fs));fs=load(argv[2],&b,&i);
 link_bytes(fs,"/posixdir/moved","note");link_bytes(fs,"/dirlink","posixdir");link_bytes(fs,"/abs","/disk/posixdir/note");link_bytes(fs,"/posixdir/dangling","missing");link_bytes(fs,"/posixdir/cycle","cycle");
 ext2_ino_t a,c;assert(!ext2fs_namei(fs,2,2,"/posixdir/note",&a)&&!ext2fs_namei_follow(fs,2,2,"/posixdir/moved",&c)&&a==c);ext2_file_t file;unsigned char out[10];assert(!ext2fs_file_open(fs,a,0,&file));read_at(file,0,out,sizeof(out));assert(!memcmp(out,"native-sdk",10)&&!ext2fs_file_close(file));assert(!ext2fs_close(fs));
 fs=load(argv[3],&b,&i);assert(b==bb&&i==bi&&ext2fs_namei(fs,2,2,"/posixdir",&a)&&ext2fs_namei(fs,2,2,"/dirlink",&a));assert(!ext2fs_close(fs));puts("[EXTERNAL] PASS fast symlink inode bytes, relative link resolution, target content, free blocks and inodes after cleanup");return 0;}
