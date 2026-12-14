/* Exercise the exact editor, renderer, native file-call choices and input loop
 * with host-side mocks. This is not a QEMU/hardware integration test. */
#define VIBENOTE_HOST_TEST 1
#define main notepad_main
#include "notepad.c"
#undef main
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "abi/native_elf.h"

int vibe_errno;
static unsigned char disk_bytes[NOTE_MAX+1];
static unsigned disk_len, disk_pos, disk_exists, save_count, create_count, replace_count;
static uint32_t frame[W*H];
static unsigned blits, frames, present_retry, closed, opened;
static const struct vm_input_event *events;
static unsigned event_count, event_pos;
int vibe_printf(const char *f,...){va_list a;va_start(a,f);int r=vprintf(f,a);va_end(a);return r;}
int vibe_snprintf(char *b,size_t n,const char *f,...){va_list a;va_start(a,f);int r=vsnprintf(b,n,f,a);va_end(a);return r;}
int vibe_lstat(const char *p,struct vm_stat *st){assert(!strcmp(p,"/disk/notepad.txt"));if(!disk_exists){vibe_errno=2;return -1;}memset(st,0,sizeof(*st));st->mode=0100644;st->inode=42;st->size=disk_len;return 0;}
long vibe_open(const char *p,unsigned f){assert(!strcmp(p,"/disk/notepad.txt")&&disk_exists&&f==VM_O_READ);disk_pos=0;return 3;}
long vibe_read(unsigned fd,void *b,size_t n){assert(fd==3);if(n>5)n=5;if(n>disk_len-disk_pos)n=disk_len-disk_pos;memcpy(b,disk_bytes+disk_pos,n);disk_pos+=(unsigned)n;return (long)n;}
long vibe_close(unsigned fd){assert(fd==3);return 0;}
long note_mutation(unsigned op,const char *p,const void *b,unsigned n){assert(!strcmp(p,"/disk/notepad.txt"));assert(op==52||op==58);if(op==52){assert(!disk_exists);create_count++;}else{assert(disk_exists);replace_count++;}assert(n<=NOTE_MAX);memcpy(disk_bytes,b,n);disk_bytes[n]=0;disk_len=n;disk_exists=1;save_count++;return 0;}
int vibe_display_open(struct vm_display_info *d){assert(!opened);opened=1;*d=(struct vm_display_info){W,H,W*4,VM_PIX_XRGB8888};return 0;}
int vibe_display_close(void){assert(opened);opened=0;closed++;return 0;}
int vibe_input_info(struct vm_input_info *i){*i=(struct vm_input_info){2,0};return 0;}
int vibe_input_read(struct vm_input_event *e){if(event_pos==event_count){fprintf(stderr,"event script exhausted\n");abort();}*e=events[event_pos++];if(e->type==65535){vibe_errno=11;return -1;}return 0;}
int vibe_nanosleep(uint64_t n){(void)n;return 0;}
int vibe_display_blit(const struct vm_display_blit *b){assert(b->x==0&&b->width==W&&b->stride==W*4&&b->y+b->height<=H&&b->width*b->height*4<=65536);memcpy(frame+b->y*W,(void*)(uintptr_t)b->pixels,b->width*b->height*4);blits++;return 0;}
int vibe_display_present(void){if(!present_retry){present_retry=1;vibe_errno=11;return -1;}present_retry=0;frames++;return 0;}
#define K(code,val) {VM_EV_KEY,code,val}
#define R(code,val) {VM_EV_REL,code,val}
#define FRAME {65535,0,0}
static void run(const struct vm_input_event *e,unsigned n){
    memset(&doc,0,sizeof(doc));memset(&keys,0,sizeof(keys));mx=320;my=240;dragging=quit=close_pending=0;exists=0;file_inode=0;
    event_pos=0;events=e;event_count=n;
    char *args[]={"/disk/bin/notepad",0};assert(notepad_main(1,args,0)==0);assert(event_pos==event_count);assert(!opened);
}
static void test_model(void){
    struct note n={0};struct note_keys k={0};
    assert(note_key(&n,&k,42,1)==NOTE_NONE);assert(note_key(&n,&k,54,1)==NOTE_NONE);note_key(&n,&k,42,0);assert(note_key(&n,&k,30,1)==NOTE_DRAW);assert(n.data[0]=='A');note_key(&n,&k,54,0);
    note_key(&n,&k,58,1);note_key(&n,&k,48,1);assert(n.data[1]=='B');note_key(&n,&k,42,1);note_key(&n,&k,46,1);note_key(&n,&k,2,1);note_key(&n,&k,42,0);assert(!strcmp(n.data,"ABc!"));
    note_key(&n,&k,58,1);note_key(&n,&k,28,1);note_key(&n,&k,32,1);note_key(&n,&k,32,2);assert(!strcmp(n.data,"ABc!\ndd"));
    note_key(&n,&k,103,1);assert(n.pos==2);note_key(&n,&k,107,1);assert(n.pos==4);note_key(&n,&k,111,1);assert(!strcmp(n.data,"ABc!dd"));
    note_key(&n,&k,29,1);assert(note_key(&n,&k,31,1)==NOTE_SAVE);note_key(&n,&k,30,1);note_key(&n,&k,29,0);assert(n.pos==n.len&&n.mark==0);note_key(&n,&k,45,1);assert(!strcmp(n.data,"x"));
    note_key(&n,&k,102,1);note_key(&n,&k,42,1);note_key(&n,&k,106,1);note_key(&n,&k,42,0);note_key(&n,&k,14,1);assert(n.len==0&&n.data[0]==0);
    for(unsigned i=0;i<NOTE_MAX;i++)assert(note_insert(&n,"a",1)==NOTE_DRAW);
    assert(n.len==NOTE_MAX&&n.left>0&&note_insert(&n,"b",1)==NOTE_FULL);assert(n.data[NOTE_MAX]==0);assert(note_erase(&n,1)==NOTE_DRAW);
    memset(&n,0,sizeof(n));for(unsigned i=0;i<NOTE_ROWS+6;i++)note_insert(&n,"a\n",2);assert(n.top>0);note_key(&n,&k,29,1);note_key(&n,&k,102,1);note_key(&n,&k,29,0);assert(n.pos==0&&n.top==0&&n.left==0);
    puts("[MODEL] PASS key mapping, modifiers, repeat, line navigation, selection, erase, capacity and scroll");
}
static void verify_elf(const char *p){FILE *f=fopen(p,"rb");assert(f);unsigned char *b=malloc(NM_IMAGE+1);assert(b);size_t n=fread(b,1,NM_IMAGE+1,f);assert(!ferror(f));fclose(f);assert(n<=NM_IMAGE);uint8_t perms[NM_PAGES];uint64_t entry=0;assert(!nm_elf_plan(b,n,perms,&entry));assert(entry==NM_BASE);free(b);printf("[ELF] PASS original VibeMach loader accepted %zu-byte executable at 0x%llx\n",n,(unsigned long long)entry);}
int main(int argc,char **argv){
    assert(argc>=2);verify_elf(argv[1]);test_model();
    const struct vm_input_event first[]={
        K(42,1),K(35,1),K(42,0),K(18,1),K(38,1),K(38,1),K(24,1),K(51,1),K(57,1),K(42,1),K(47,1),K(42,0),K(23,1),K(48,1),K(18,1),K(42,1),K(50,1),K(42,0),K(30,1),K(46,1),K(35,1),K(42,1),K(2,1),K(42,0),K(28,1),K(2,1),K(3,1),K(4,1),FRAME,
        K(29,1),K(31,1),K(29,0),FRAME,K(1,1)
    };
    run(first,sizeof(first)/sizeof(*first));assert(create_count==1&&!replace_count&&save_count==1);assert(!strcmp((char*)disk_bytes,"Hello, VibeMach!\n123"));
    if(argc>2){FILE *f=fopen(argv[2],"wb");assert(f);fprintf(f,"P6\n%d %d\n255\n",W,H);for(unsigned i=0;i<W*H;i++){unsigned char b[3]={(unsigned char)(frame[i]>>16),(unsigned char)(frame[i]>>8),(unsigned char)frame[i]};assert(fwrite(b,1,3,f)==3);}fclose(f);}
    const struct vm_input_event second[]={K(29,1),K(107,1),K(29,0),K(14,1),K(14,1),K(14,1),K(42,1),K(2,1),K(42,0),FRAME,K(60,1),FRAME,K(1,1)};
    run(second,sizeof(second)/sizeof(*second));assert(create_count==1&&replace_count==1&&save_count==2);assert(!strcmp((char*)disk_bytes,"Hello, VibeMach!\n!"));
    const struct vm_input_event third[]={K(30,1),FRAME,K(1,1),FRAME,K(1,1)};
    run(third,sizeof(third)/sizeof(*third));assert(save_count==2&&doc.modified&&close_pending);assert(!strcmp((char*)disk_bytes,"Hello, VibeMach!\n!"));
    const struct vm_input_event fourth[]={R(0,-230),R(1,-190),K(272,1),K(272,0),FRAME,K(1,1)};
    run(fourth,sizeof(fourth)/sizeof(*fourth));assert(save_count==3&&replace_count==2);assert(closed==4&&frames>8&&blits==frames*(H/TILE));
    printf("[HOST GUI] PASS %u frames, %u blits, create/reopen/replace, mouse Save, discard guard, clean close\n",frames,blits);
    return 0;
}
