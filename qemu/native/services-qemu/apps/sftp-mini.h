/* SPDX-License-Identifier: GPL-3.0-only */
/* SFTP v3 bounded single-handle subset. No arbitrary paths, links, overwrite,
 * execution, permissions changes or incomplete upload publication. */
#define SF_ROOT "/disk/ssh-share"
#define SF_CAP 35000u
static uint8_t sf_input[SF_CAP],sf_reply[8192],sf_upload[MAX_FILE];
static unsigned sf_used,sf_version,sf_kind,sf_size,sf_token,sf_next;
static long sf_fd=-1;
static char sf_path[64];
static void sftp_reset(void){if(sf_fd>=0)vibe_close((unsigned)sf_fd);sf_fd=-1;sf_used=sf_version=sf_kind=sf_size=sf_token=0;crypto_wipe(sf_upload,sizeof(sf_upload));}
static int sf_send(unsigned type,unsigned n){put32(sf_reply,n+1);sf_reply[4]=(uint8_t)type;return ch_data(sf_reply,n+5);}
static int sf_status(unsigned id,unsigned code){put32(sf_reply+5,id);put32(sf_reply+9,code);unsigned n=8+addname(sf_reply+13,code?"Unavailable":"OK");n+=addname(sf_reply+5+n,"");return sf_send(101,n);}
static int sf_root_ok(void){struct vm_stat st;return !vibe_lstat(SF_ROOT,&st)&&(st.mode&0170000)==0040000;}
static int sf_name(const uint8_t *name,unsigned n){if(!n||n>40||name[0]=='.')return 0;for(unsigned i=0;i<n;i++){unsigned c=name[i];if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||c=='.'))return 0;}return 1;}
static int sf_resolve(reader *r,char path[64]){unsigned n;const uint8_t *p=rs(r,&n);if(r->bad||!sf_root_ok())return -1;if(n==1&&(p[0]=='.'||p[0]=='/')){strcpy(path,SF_ROOT);return 0;}if(n&&*p=='/'){p++;n--;}if(n>=2&&p[0]=='.'&&p[1]=='/'){p+=2;n-=2;}if(!sf_name(p,n))return -1;memcpy(path,SF_ROOT,sizeof(SF_ROOT)-1);path[sizeof(SF_ROOT)-1]='/';memcpy(path+sizeof(SF_ROOT),p,n);path[sizeof(SF_ROOT)+n]=0;return 1;}
static int sf_info(const char *p,struct vm_stat *st){if(vibe_lstat(p,st))return 0;unsigned m=st->mode&0170000;return m==0040000||(m==0100000&&st->links==1);}
static unsigned sf_attrs(uint8_t *p,const struct vm_stat *st){put32(p,5);put64(p+4,st->size);put32(p+12,st->mode);return 16;}
static int sf_handle(unsigned id){sf_token=++sf_next;if(!sf_token)sf_token=++sf_next;put32(sf_reply+5,id);put32(sf_reply+9,4);put32(sf_reply+13,sf_token);return sf_send(102,12);}
static int sf_valid_handle(reader *r){unsigned n;const uint8_t *p=rs(r,&n);return sf_kind&&n==4&&get32(p)==sf_token;}
static int sf_names(unsigned id,const char *name,const struct vm_stat *st){put32(sf_reply+5,id);put32(sf_reply+9,1);unsigned n=8+addname(sf_reply+13,name);n+=addname(sf_reply+5+n,name);n+=sf_attrs(sf_reply+5+n,st);return sf_send(104,n);}
static int sf_packet(const uint8_t *p,unsigned n){if(!n)return 0;reader r={p+1,n-1,0};unsigned type=p[0];if(type==1&&!sf_version){unsigned v=r32(&r);if(!done(&r)||v<3)return 0;sf_version=3;put32(sf_reply+5,3);return sf_send(2,4);}if(!sf_version)return 0;unsigned id=r32(&r);if(r.bad)return 0;char path[64];struct vm_stat st;int kind;
 switch(type){
 case 16:case 7:case 17: /* REALPATH, LSTAT, STAT */
  kind=sf_resolve(&r,path);if(kind<0||!done(&r)||!sf_info(path,&st))return sf_status(id,2);if(type==16)return sf_names(id,kind?path+sizeof(SF_ROOT)-1:"/",&st);put32(sf_reply+5,id);return sf_send(105,4+sf_attrs(sf_reply+9,&st));
 case 3:{kind=sf_resolve(&r,path);unsigned flags=r32(&r),attr=r32(&r);/* Clients commonly supply permissions, size or times on create. Validate bounded attrs. */if(attr&~15u)return sf_status(id,8);if(attr&1)r64(&r);if(attr&2){r32(&r);r32(&r);}if(attr&4)r32(&r);if(attr&8){r32(&r);r32(&r);}if(!done(&r)||kind!=1||sf_kind)return sf_status(id,4);if(flags==1){if(!sf_info(path,&st)||(st.mode&0170000)!=0100000)return sf_status(id,2);sf_fd=vibe_open(path,VM_O_READ);if(sf_fd<0)return sf_status(id,4);sf_kind=1;}else if(allow_upload&&(flags==26||flags==58)){if(!vibe_lstat(path,&st)||vibe_errno!=2)return sf_status(id,3);sf_kind=2;sf_size=0;strcpy(sf_path,path);}else return sf_status(id,3);return sf_handle(id);}
 case 11:kind=sf_resolve(&r,path);if(kind||!done(&r)||sf_kind)return sf_status(id,4);sf_fd=vibe_open(path,VM_O_READ);if(sf_fd<0)return sf_status(id,4);sf_kind=3;return sf_handle(id);
 case 12:{if(!sf_valid_handle(&r)||!done(&r)||sf_kind!=3)return sf_status(id,4);char name[64];for(unsigned tries=0;tries<64;tries++){long z=vibe_readdir((unsigned)sf_fd,name,sizeof(name));if(z<=0)return sf_status(id,z?4:1);if((unsigned)z>=sizeof(name))return sf_status(id,4);name[z]=0;if(!sf_name((uint8_t*)name,(unsigned)z))continue;int len=vibe_snprintf(path,sizeof(path),SF_ROOT "/%s",name);if(len<0||(unsigned)len>=sizeof(path)||!sf_info(path,&st))continue;return sf_names(id,name,&st);}return sf_status(id,1);}
 case 8:if(!sf_valid_handle(&r)||!done(&r))return sf_status(id,4);if(sf_kind==2){memset(&st,0,sizeof(st));st.mode=0100644;st.size=sf_size;}else if(vibe_fstat((unsigned)sf_fd,&st))return sf_status(id,4);put32(sf_reply+5,id);return sf_send(105,4+sf_attrs(sf_reply+9,&st));
 case 5:{if(!sf_valid_handle(&r)||sf_kind!=1)return sf_status(id,4);uint64_t off=r64(&r);unsigned len=r32(&r);if(!done(&r)||!len||off>INT64_MAX)return sf_status(id,4);if(len>4096)len=4096;if(vibe_lseek((unsigned)sf_fd,(int64_t)off,0)<0)return sf_status(id,4);long z=vibe_read((unsigned)sf_fd,sf_reply+13,len);if(z<=0)return sf_status(id,z?4:1);put32(sf_reply+5,id);put32(sf_reply+9,(uint32_t)z);return sf_send(103,8+(unsigned)z);}
 case 6:{if(!sf_valid_handle(&r)||sf_kind!=2)return sf_status(id,4);uint64_t off=r64(&r);unsigned len;const uint8_t *bytes=rs(&r,&len);if(!done(&r)||off!=sf_size||len>MAX_FILE-sf_size){crypto_wipe(sf_upload,sizeof(sf_upload));sf_kind=sf_size=0;return sf_status(id,4);}memcpy(sf_upload+sf_size,bytes,len);sf_size+=len;return sf_status(id,0);}
 case 4:{if(!sf_valid_handle(&r)||!done(&r))return sf_status(id,4);int err=0;if(sf_kind==2){err=!sf_root_ok()||!vibe_lstat(sf_path,&st)||vibe_errno!=2||vibe_create(sf_path,sf_upload,sf_size);crypto_wipe(sf_upload,sizeof(sf_upload));}else err=vibe_close((unsigned)sf_fd)!=0;sf_fd=-1;sf_kind=sf_size=sf_token=0;return sf_status(id,err?4:0);}
 default:return sf_status(id,8);
 }}
static int sftp_feed(const uint8_t *p,unsigned n){while(n){unsigned take=SF_CAP-sf_used;if(take>n)take=n;if(!take)return 0;memcpy(sf_input+sf_used,p,take);sf_used+=take;p+=take;n-=take;while(sf_used>=4){unsigned len=get32(sf_input);if(!len||len>SF_CAP-4)return 0;if(sf_used<4+len)break;if(!sf_packet(sf_input+4,len))return 0;sf_used-=4+len;memmove(sf_input,sf_input+4+len,sf_used);}}return 1;}
