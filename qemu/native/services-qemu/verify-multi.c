/* Independent libext2fs verification of the multi-group test artifacts. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <ext2fs/ext2fs.h>
struct counts {unsigned b[8],i[8],d[8];};
static ext2_filsys load(const char *p,struct counts *c){
    ext2_filsys fs;assert(!ext2fs_open(p,0,0,0,unix_io_manager,&fs));assert(!ext2fs_read_bitmaps(fs));assert(fs->blocksize==4096&&fs->group_desc_count==2&&!(fs->super->s_feature_incompat&EXT3_FEATURE_INCOMPAT_RECOVER));memset(c,0,sizeof(*c));unsigned tb=0,ti=0;
    for(dgrp_t g=0;g<fs->group_desc_count;g++){
        for(blk64_t b=ext2fs_group_first_block2(fs,g);b<=ext2fs_group_last_block2(fs,g);b++)if(!ext2fs_test_block_bitmap2(fs->block_map,b))c->b[g]++;
        for(ext2_ino_t i=g*fs->super->s_inodes_per_group+1;i<=(g+1)*fs->super->s_inodes_per_group;i++){
            if(!ext2fs_test_inode_bitmap2(fs->inode_map,i))c->i[g]++;else{struct ext2_inode r;assert(!ext2fs_read_inode(fs,i,&r));if(LINUX_S_ISDIR(r.i_mode))c->d[g]++;}
        }
        assert(c->b[g]==ext2fs_bg_free_blocks_count(fs,g)&&c->i[g]==ext2fs_bg_free_inodes_count(fs,g)&&c->d[g]==ext2fs_bg_used_dirs_count(fs,g));tb+=c->b[g];ti+=c->i[g];
    }
    assert(tb==ext2fs_free_blocks_count(fs->super)&&ti==fs->super->s_free_inodes_count);return fs;
}
int main(int argc,char **argv){
    assert(argc==4);struct counts baseline,cross,clean;ext2_filsys fs=load(argv[1],&baseline);assert(!ext2fs_close(fs));fs=load(argv[2],&cross);
    ext2_ino_t ino;struct ext2_inode raw;assert(!ext2fs_namei(fs,2,2,"/cross",&ino)&&ino>fs->super->s_inodes_per_group);assert(!ext2fs_read_inode(fs,ino,&raw)&&raw.i_size==8192&&raw.i_blocks==16);
    ext2_file_t file;assert(!ext2fs_file_open(fs,ino,0,&file));unsigned char buf[8192];unsigned n;assert(!ext2fs_file_read(file,buf,sizeof(buf),&n)&&n==sizeof(buf));for(unsigned k=0;k<n;k++)assert(buf[k]==k%251);assert(!ext2fs_file_close(file));
    blk64_t a,b;assert(!ext2fs_bmap2(fs,ino,&raw,0,0,0,0,&a)&&!ext2fs_bmap2(fs,ino,&raw,0,0,1,0,&b));assert(a>=fs->super->s_blocks_per_group&&b<fs->super->s_blocks_per_group&&cross.b[1]==0);assert(!ext2fs_close(fs));
    fs=load(argv[3],&clean);assert(!memcmp(&clean,&baseline,sizeof(clean)));assert(ext2fs_namei(fs,2,2,"/cross",&ino)&&ext2fs_namei(fs,2,2,"/group",&ino));assert(!ext2fs_close(fs));
    puts("[EXTERNAL] PASS multi-group inode, two physical groups, exact bytes, all allocation/directory counters, complete reclamation");return 0;
}
