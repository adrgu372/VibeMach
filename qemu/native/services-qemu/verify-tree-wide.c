/* Independent libext2fs reader and allocation-accounting check. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <ext2fs/ext2fs.h>
static ext2_filsys load(const char *path,uint64_t *blocks,uint64_t *inodes){
    ext2_filsys fs;assert(!ext2fs_open(path,0,0,0,unix_io_manager,&fs));assert(!ext2fs_read_bitmaps(fs));assert(fs->blocksize==4096&&!(fs->super->s_feature_incompat&EXT3_FEATURE_INCOMPAT_RECOVER));
    *blocks=*inodes=0;
    for(dgrp_t g=0;g<fs->group_desc_count;g++){
        uint64_t freeb=0,freei=0;blk64_t lo=ext2fs_group_first_block2(fs,g),hi=ext2fs_group_last_block2(fs,g);
        for(blk64_t k=lo;k<=hi;k++)if(!ext2fs_test_block_bitmap2(fs->block_map,k))freeb++;
        for(unsigned j=0;j<fs->super->s_inodes_per_group;j++)if(!ext2fs_test_inode_bitmap2(fs->inode_map,(ext2_ino_t)(g*fs->super->s_inodes_per_group+j+1)))freei++;
        assert(freeb==ext2fs_bg_free_blocks_count(fs,g)&&freei==ext2fs_bg_free_inodes_count(fs,g));*blocks+=freeb;*inodes+=freei;
    }
    assert(*blocks==ext2fs_free_blocks_count(fs->super)&&*inodes==fs->super->s_free_inodes_count);return fs;
}
static void read_at(ext2_file_t file,uint64_t off,unsigned char *out,unsigned n){__u64 pos;unsigned got;assert(!ext2fs_file_llseek(file,off,EXT2_SEEK_SET,&pos)&&pos==off&&!ext2fs_file_read(file,out,n,&got)&&got==n);}
int main(int argc,char **argv){
    assert(argc==6);uint64_t bb,bi,b,i;ext2_filsys fs=load(argv[1],&bb,&bi);assert(!ext2fs_close(fs));fs=load(argv[2],&b,&i);
    ext2_ino_t a,c;struct ext2_inode r;ext2_file_t file;unsigned char buf[8192];
    assert(!ext2fs_namei(fs,2,2,"/tree",&a)&&!ext2fs_namei(fs,2,2,"/tree-link",&c)&&a==c&&!ext2fs_read_inode(fs,a,&r));
    struct ext3_extent_header h;memcpy(&h,r.i_block,sizeof(h));assert(h.eh_depth==2&&r.i_links_count==2&&EXT2_I_SIZE(&r)==900ull*8192&&r.i_blocks>900*8);
    assert(!ext2fs_file_open(fs,a,0,&file));for(unsigned k=0;k<900;k++){read_at(file,(uint64_t)k*sizeof(buf),buf,sizeof(buf));for(unsigned j=0;j<sizeof(buf);j++)assert(buf[j]==(j==17?k%251+1:0));}
    assert(!ext2fs_file_close(file)&&!ext2fs_close(fs));fs=load(argv[3],&b,&i);assert(b==bb&&i==bi&&ext2fs_namei(fs,2,2,"/tree",&a)&&ext2fs_namei(fs,2,2,"/tree-link",&a));assert(!ext2fs_close(fs));
    puts("[EXTERNAL] PASS depth-2 900-extent tree, all bytes/holes, shared inode/link count, final deletion and allocation reclamation");
    fs=load(argv[4],&bb,&bi);assert(fs->group_desc_count==129&&fs->desc_blocks==2&&!ext2fs_close(fs));fs=load(argv[5],&b,&i);assert(b==bb-1&&i==bi&&fs->group_desc_count==129&&fs->desc_blocks==2);
    assert(!ext2fs_namei(fs,2,2,"/wide",&a)&&a>128*fs->super->s_inodes_per_group&&!ext2fs_read_inode(fs,a,&r)&&EXT2_I_SIZE(&r)==16);
    assert(!ext2fs_file_open(fs,a,0,&file));read_at(file,0,buf,16);assert(!memcmp(buf,"second GDT block",16));assert(!ext2fs_file_close(file)&&!ext2fs_close(fs));
    puts("[EXTERNAL] PASS 129-group volume, second GDT block, independent group counters and group-128 file bytes");return 0;
}
