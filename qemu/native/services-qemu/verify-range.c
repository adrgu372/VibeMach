/* Independent e2fsprogs check; does not include VibeMach storage code. */
#include <assert.h>
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <ext2fs/ext2fs.h>
#define MAX_SIZE (UINT64_C(0xffffffff)*4096)
#define CHUNK (256u*1024u)
static ext2_filsys load(const char *path,unsigned *blocks,unsigned *inodes){
    ext2_filsys fs;assert(!ext2fs_open(path,0,0,0,unix_io_manager,&fs));assert(!ext2fs_read_bitmaps(fs));assert(fs->blocksize==4096&&fs->group_desc_count==1&&!(fs->super->s_feature_incompat&EXT3_FEATURE_INCOMPAT_RECOVER));
    *blocks=*inodes=0;for(blk64_t k=0;k<ext2fs_blocks_count(fs->super);k++)if(!ext2fs_test_block_bitmap2(fs->block_map,k))(*blocks)++;
    for(ext2_ino_t k=1;k<=fs->super->s_inodes_count;k++)if(!ext2fs_test_inode_bitmap2(fs->inode_map,k))(*inodes)++;
    assert(*blocks==ext2fs_free_blocks_count(fs->super)&&*blocks==ext2fs_bg_free_blocks_count(fs,0));assert(*inodes==fs->super->s_free_inodes_count&&*inodes==ext2fs_bg_free_inodes_count(fs,0));return fs;
}
static void read_at(ext2_file_t f,uint64_t offset,unsigned char *b,unsigned n){__u64 pos;unsigned got;assert(!ext2fs_file_llseek(f,offset,EXT2_SEEK_SET,&pos)&&pos==offset);assert(!ext2fs_file_read(f,b,n,&got)&&got==n);}
int main(int argc,char **argv){
    assert(argc==4);unsigned baseb,basei,b,i;ext2_filsys fs=load(argv[1],&baseb,&basei);assert(!ext2fs_close(fs));fs=load(argv[2],&b,&i);
    ext2_ino_t ino;struct ext2_inode r;ext2_file_t file;unsigned char buf[4096];
    assert(!ext2fs_namei(fs,2,2,"/dense",&ino)&&!ext2fs_read_inode(fs,ino,&r));assert(EXT2_I_SIZE(&r)==5ull*CHUNK);assert(!ext2fs_file_open(fs,ino,0,&file));
    for(unsigned off=0;off<5*CHUNK;off+=sizeof(buf)){read_at(file,off,buf,sizeof(buf));for(unsigned k=0;k<sizeof(buf);k++)assert(buf[k]==((off%CHUNK+k)+off/CHUNK)%251);}
    assert(!ext2fs_file_close(file));
    assert(!ext2fs_namei(fs,2,2,"/huge",&ino)&&!ext2fs_read_inode(fs,ino,&r));assert(EXT2_I_SIZE(&r)==MAX_SIZE&&r.i_blocks==64);assert(!ext2fs_file_open(fs,ino,0,&file));
    read_at(file,(UINT64_C(1)<<32)+120,buf,9);assert(!memcmp(buf,"\0\0\0hello\0",9));read_at(file,MAX_SIZE-2,buf,2);assert(buf[0]==0&&buf[1]=='Z');read_at(file,UINT64_C(1)<<40,buf,sizeof(buf));for(unsigned k=0;k<sizeof(buf);k++)assert(!buf[k]);
    assert(!ext2fs_file_close(file));assert(!ext2fs_close(fs));fs=load(argv[3],&b,&i);assert(b==baseb&&i==basei);assert(ext2fs_namei(fs,2,2,"/dense",&ino)&&ext2fs_namei(fs,2,2,"/huge",&ino));assert(!ext2fs_close(fs));puts("[EXTERNAL] PASS dense 1.25 MiB, sparse 16 TiB minus 4 KiB, high logical block read, holes, allocation counters and full reclamation");return 0;
}
