/* Independent e2fsprogs library checks: never includes guest filesystem code.
 * This is a focused format/content check, not a substitute for e2fsck. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ext2fs/ext2fs.h>
#define FILE_BYTES (256u * 1024u)
#define BS 4096u
struct counts {unsigned blocks,inodes;};
static ext2_filsys open_fs(const char *path,struct counts *free_count){
    ext2_filsys fs;
    assert(!ext2fs_open(path,0,0,0,unix_io_manager,&fs));
    assert(!ext2fs_read_bitmaps(fs));
    assert(fs->blocksize==BS&&fs->group_desc_count==1);
    assert(!(fs->super->s_feature_incompat&EXT3_FEATURE_INCOMPAT_RECOVER));
    struct counts n={0};
    for(blk64_t k=fs->super->s_first_data_block;k<ext2fs_blocks_count(fs->super);k++)
        if(!ext2fs_test_block_bitmap2(fs->block_map,k))n.blocks++;
    for(ext2_ino_t k=1;k<=fs->super->s_inodes_count;k++)
        if(!ext2fs_test_inode_bitmap2(fs->inode_map,k))n.inodes++;
    assert(n.blocks==ext2fs_free_blocks_count(fs->super)&&n.blocks==ext2fs_bg_free_blocks_count(fs,0));
    assert(n.inodes==fs->super->s_free_inodes_count&&n.inodes==ext2fs_bg_free_inodes_count(fs,0));
    *free_count=n;return fs;
}
static void check_file(ext2_filsys fs,const char *name,int sparse){
    ext2_ino_t ino;struct ext2_inode raw;ext2_file_t file;
    assert(!ext2fs_namei(fs,2,2,name,&ino));
    assert(ext2fs_test_inode_bitmap2(fs->inode_map,ino));
    assert(!ext2fs_read_inode(fs,ino,&raw));
    assert(LINUX_S_ISREG(raw.i_mode)&&raw.i_size==FILE_BYTES&&raw.i_links_count==1);
    assert(raw.i_blocks==(sparse?33u:64u)*8);
    assert(!ext2fs_file_open(fs,ino,0,&file));
    unsigned char b[BS];blk64_t blocks[FILE_BYTES/BS]={0};
    ext2_extent_handle_t handle;struct ext2_extent_info info;
    assert(!ext2fs_extent_open(fs,ino,&handle));
    assert(!ext2fs_extent_get_info(handle,&info));
    assert(info.max_depth==(sparse?1:0));
    blk64_t leaf=0;
    if(sparse){
        struct ext2fs_extent root;
        assert(!ext2fs_extent_get(handle,EXT2_EXTENT_ROOT,&root));
        assert(!(root.e_flags&EXT2_EXTENT_FLAGS_LEAF));
        leaf=root.e_pblk;
        assert(leaf&&ext2fs_test_block_bitmap2(fs->block_map,leaf));
    }
    ext2fs_extent_free(handle);
    for(unsigned k=0;k<FILE_BYTES/BS;k++){
        unsigned n;assert(!ext2fs_file_read(file,b,BS,&n)&&n==BS);
        for(unsigned j=0;j<BS;j++){
            unsigned expected=sparse?(!(k%2)&&j==17?k+1:0):(k*BS+j)%251;
            assert(b[j]==expected);
        }
        assert(!ext2fs_bmap2(fs,ino,&raw,0,0,k,0,&blocks[k]));
        if(sparse&&(k%2))assert(!blocks[k]);
        else{
            assert(blocks[k]&&blocks[k]!=leaf&&ext2fs_test_block_bitmap2(fs->block_map,blocks[k]));
            for(unsigned j=0;j<k;j++)assert(blocks[j]!=blocks[k]);
        }
    }
    assert(!ext2fs_file_close(file));
    printf("[EXTERNAL] PASS %s: %u bytes, %u sectors, extent depth %d\n",name,FILE_BYTES,raw.i_blocks,info.max_depth);
}
int main(int argc,char **argv){
    assert(argc==5);struct counts baseline,dense,fragmented,clean;
    ext2_filsys fs=open_fs(argv[1],&baseline);assert(!ext2fs_close(fs));
    fs=open_fs(argv[2],&dense);check_file(fs,"/large",0);check_file(fs,"/large-copy",0);
    assert(baseline.blocks-dense.blocks==128&&baseline.inodes-dense.inodes==2);assert(!ext2fs_close(fs));
    fs=open_fs(argv[3],&fragmented);check_file(fs,"/large",1);check_file(fs,"/large-copy",0);
    assert(baseline.blocks-fragmented.blocks==97&&baseline.inodes-fragmented.inodes==2);assert(!ext2fs_close(fs));
    fs=open_fs(argv[4],&clean);ext2_ino_t ino;
    assert(ext2fs_namei(fs,2,2,"/large",&ino));assert(ext2fs_namei(fs,2,2,"/large-copy",&ino));
    assert(clean.blocks==baseline.blocks&&clean.inodes==baseline.inodes);assert(!ext2fs_close(fs));
    puts("[EXTERNAL] PASS allocation counters, holes, leaf allocation, complete block/inode reclamation");return 0;
}
