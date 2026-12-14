/* Optional host fixture generator for environments with libext2fs but no
 * mke2fs executable. Never linked into the guest. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <ext2fs/ext2fs.h>
#include <com_err.h>
static void check(errcode_t e,const char *s){if(e){fprintf(stderr,"%s: %s (%ld)\n",s,error_message(e),(long)e);exit(1);}}
static void add(ext2_filsys fs,ext2_ino_t parent,const char *name,const void *data,unsigned len){
    ext2_ino_t i;struct ext2_inode v={0};ext2_file_t file;unsigned written;
    check(ext2fs_new_inode(fs,parent,LINUX_S_IFREG|0644,0,&i),"new inode");ext2fs_inode_alloc_stats2(fs,i,1,0);
    v.i_mode=LINUX_S_IFREG|0755;v.i_links_count=1;v.i_flags=EXT4_EXTENTS_FL;
    struct ext3_extent_header *h=(void*)v.i_block;h->eh_magic=EXT3_EXT_MAGIC;h->eh_max=4;
    check(ext2fs_write_new_inode(fs,i,&v),"write inode");check(ext2fs_link(fs,parent,name,i,EXT2_FT_REG_FILE),"link");
    check(ext2fs_file_open(fs,i,EXT2_FILE_WRITE,&file),"open");check(ext2fs_file_write(file,data,len,&written),"write");if(written!=len)exit(1);check(ext2fs_file_close(file),"close file");
}
int main(int argc,char **argv){if(argc!=3&&argc!=4)return 2;int multi=argc==4&&!strcmp(argv[3],"--multi"),wide=argc==4&&!strcmp(argv[3],"--wide"),window=argc==4&&!strcmp(argv[3],"--wide-window");if(argc==4&&!multi&&!wide&&!window)return 2;wide|=window;unsigned group_blocks=window?8192:2048;FILE *in=fopen(argv[2],"rb");if(!in)return 2;unsigned char *elf=malloc(262144);unsigned n=fread(elf,1,262144,in);fclose(in);if(!n||n==262144)return 2;
    int fd=open(argv[1],O_CREAT|O_TRUNC|O_RDWR,0644);if(fd<0||ftruncate(fd,wide?(off_t)129*group_blocks*4096:16*1024*1024))return 2;close(fd);
    struct ext2_super_block sb={0};sb.s_blocks_count=wide?129*group_blocks:4096;if(multi||wide)sb.s_blocks_per_group=group_blocks;sb.s_log_block_size=2;sb.s_rev_level=1;sb.s_inode_size=256;sb.s_inodes_count=wide?129*32:1024;sb.s_feature_incompat=EXT3_FEATURE_INCOMPAT_EXTENTS|EXT2_FEATURE_INCOMPAT_FILETYPE;sb.s_feature_ro_compat=EXT2_FEATURE_RO_COMPAT_SPARSE_SUPER|EXT2_FEATURE_RO_COMPAT_LARGE_FILE;sb.s_state=EXT2_VALID_FS;
    ext2_filsys fs;check(ext2fs_initialize(argv[1],EXT2_FLAG_RW,&sb,unix_io_manager,&fs),"initialize");const unsigned char uuid[16]={0x76,0x69,0x62,0x65,0x08,0x00,0x40,0x00,0x80,0x00,0x00,0x00,0x00,0x00,0x00,0x01};memcpy(fs->super->s_uuid,uuid,16);
    check(ext2fs_allocate_tables(fs),"allocate tables");
    check(ext2fs_mkdir(fs,EXT2_ROOT_INO,EXT2_ROOT_INO,0),"root");for(unsigned i=1;i<EXT2_FIRST_INODE(fs->super);i++)if(i!=EXT2_ROOT_INO)ext2fs_inode_alloc_stats2(fs,i,1,0);
    check(ext2fs_mkdir(fs,EXT2_ROOT_INO,0,"lost+found"),"lost+found");
    check(ext2fs_mkdir(fs,EXT2_ROOT_INO,0,"bin"),"bin");ext2_ino_t bin;check(ext2fs_lookup(fs,EXT2_ROOT_INO,"bin",3,0,&bin),"lookup bin");
    const char msg[]="VibeMach EXT4 storage OK\n";add(fs,EXT2_ROOT_INO,"hello.txt",msg,sizeof(msg)-1);add(fs,bin,"hello",elf,n);free(elf);
    unsigned char pattern[12345];for(unsigned j=0;j<sizeof(pattern);j++)pattern[j]=(unsigned char)(j%251);add(fs,EXT2_ROOT_INO,"pattern.bin",pattern,sizeof(pattern));
    char persist[64];memset(persist,' ',sizeof(persist));memcpy(persist,"VibeMach persistent storage",27);persist[63]='\n';add(fs,EXT2_ROOT_INO,"persist.txt",persist,sizeof(persist));
    if(wide){
        if(fs->group_desc_count!=129||fs->desc_blocks!=2)return 2;
        ext2_ino_t i=128*fs->super->s_inodes_per_group+1;struct ext2_inode v={0};
        if(ext2fs_test_inode_bitmap2(fs->inode_map,i))return 2;
        ext2fs_inode_alloc_stats2(fs,i,1,0);v.i_mode=LINUX_S_IFREG|0644;v.i_links_count=1;v.i_flags=EXT4_EXTENTS_FL;
        struct ext3_extent_header *h=(void*)v.i_block;h->eh_magic=EXT3_EXT_MAGIC;h->eh_max=4;
        check(ext2fs_write_new_inode(fs,i,&v),"wide inode");check(ext2fs_link(fs,EXT2_ROOT_INO,"wide",i,EXT2_FT_REG_FILE),"wide link");
    }
    check(ext2fs_add_journal_inode(fs,1024,0),"journal");
    check(ext2fs_calculate_summary_stats(fs,0),"summary");for(dgrp_t g=0;g<fs->group_desc_count;g++){ext2fs_bg_itable_unused_set(fs,g,0);ext2fs_bg_flags_clear(fs,g,EXT2_BG_INODE_UNINIT|EXT2_BG_BLOCK_UNINIT);}fs->super->s_state=EXT2_VALID_FS;ext2fs_mark_super_dirty(fs);check(ext2fs_close(fs),"close fs");return 0;
}
