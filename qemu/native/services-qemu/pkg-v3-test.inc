/* Host filesystem adapter for real VPKG3 install/check routines. */
static void signed_copy(const char *from,const char *to,const uint8_t sk[64]){
    size_t n;uint8_t *wire=readall(hp(from),&n);assert(n>=sizeof(struct p3_header));
    struct update_envelope envelope={.magic={'V','U','P','D'},.version=1};
    const char domain[]="VibeMach/VibeUpdate/v1";uint8_t msg[sizeof(domain)+32];
    memcpy(msg,domain,sizeof(domain));memcpy(msg+sizeof(domain),((struct p3_header*)wire)->digest,32);
    crypto_ed25519_sign(envelope.signature,sk,msg,sizeof(msg));
    FILE *f=fopen(hp(to),"wb");assert(f&&fwrite(&envelope,1,sizeof(envelope),f)==sizeof(envelope)&&fwrite(wire,1,n,f)==n&&!fclose(f));free(wire);
}
int main(int argc,char **argv){
    assert(argc==2);assert(realpath(argv[1],sandbox));
    char v[16],exe[64];
    char *build[]={"vpkg","build3","native","--version","1.0.0","--data-only","--add","lib/large=/disk/repo/sdk-1.2.5.vpkg","--output","/disk/native.vpkg",0};
    assert(!p3_native_build(10,build));assert(p3_native_build(10,build)==-17);
    assert(!p3_command("/disk/native.vpkg",0,0,0));
    assert(!p3_command("/disk/repo/sdk-1.2.5.vpkg",0,0,0));
    assert(p3_command("/disk/tool.vpkg",0,1,0)==-2);
    assert(!p3_command("/disk/tool.vpkg",0,1,1));
    assert(!read_active("sdk",v)&&!strcmp(v,"1.2.5"));
    assert(!read_active("tool",v)&&!strcmp(v,"1.0.0"));
    assert(!p3_resolve("tool",v,exe,0)&&!strcmp(exe,"/disk/apps/tool/1.0.0/main"));
    assert(!p3_resolve("sdk","1.2.5",exe,0)&&!exe[0]);
    assert(!p3_command("/disk/tool.vpkg",0,1,1));
    uint8_t seed[32]={3},pk[32],sk[64];crypto_ed25519_key_pair(sk,pk,seed);
    signed_copy("/disk/tool.vpkg","/disk/tool.vupd",sk);
    assert(p3_command("/disk/tool.vupd",pk,1,0)==-129);
    assert(p3_command("/disk/tool.vupd",pk,1,1)==-2);
    signed_copy("/disk/repo/sdk-1.2.5.vpkg","/disk/repo/sdk-1.2.5.vupd",sk);
    assert(!p3_command("/disk/tool.vupd",pk,1,1));crypto_wipe(sk,sizeof(sk));
    assert(p3_command("/disk/corrupt.vpkg",0,1,1)==-84);
    assert(read_active("bad",v)==-2);
    assert(p3_command("/disk/a.vpkg",0,1,1)==-40);
    assert(read_active("a",v)==-2);assert(read_active("b",v)==-2);
    struct vm_stat st;
    assert(!vibe_lstat("/disk/apps/sdk/1.2.5/lib/large",&st)&&st.size==34u*1024u*1024u);
    assert(!vibe_replace_file("/disk/apps/sdk/1.2.5/include/a.h","x",1));
    assert(p3_resolve("tool","1.0.0",exe,0)==-84);
    puts("[VPKG3] PASS streaming 34 MiB, nested SDK data, local dependency recursion, immutable reinstall, corruption, cycle rejection");
    return 0;
}
