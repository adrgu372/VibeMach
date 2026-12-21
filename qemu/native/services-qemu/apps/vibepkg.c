#include "vibe/libc.h"
#include "abi/native_elf.h"
#include "pkg-sha256.h"
#include "monocypher-ed25519.h"

#define INSTALL_ROOT "/disk/apps"
#define PATH_BYTES 64u
#define NAME_LIMIT 23u
#define VERSION_LIMIT 15u
#define MODE_MASK 0170000u
#define MODE_DIRECTORY 0040000u
#define MODE_FILE 0100000u

struct package_header {
    char magic[4];
    uint32_t format, payload_bytes, reserved;
    char name[32], version[16];
    uint8_t digest[32];
};
_Static_assert(sizeof(struct package_header) == 96 && offsetof(struct package_header, digest) == 64,
               "VPKG v1 wire layout");

struct package {
    struct package_header header;
    void *payload;
    size_t mapped;
};

struct update_envelope {
    char magic[4];
    uint32_t version;
    uint8_t signature[64];
};
_Static_assert(sizeof(struct update_envelope) == 72, "VibeUpdate v1 wire layout");

static int valid_name(const char *name) {
    if (*name < 'a' || *name > 'z') return 0;
    size_t n = 0;
    for (; name[n]; n++) {
        char c = name[n];
        if (n == NAME_LIMIT || !((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-'))
            return 0;
    }
    return 1;
}

static int digit(char c) { return c >= '0' && c <= '9'; }

static int valid_version(const char *version) {
    size_t n = 0;
    for (unsigned field = 0; field < 3; field++) {
        if (!digit(version[n]) || (version[n] == '0' && digit(version[n + 1]))) return 0;
        do {
            n++;
            if (n > VERSION_LIMIT) return 0;
        } while (digit(version[n]));
        if (field == 2) return version[n] == 0;
        if (version[n++] != '.') return 0;
    }
    return 0;
}

static int canonical_field(const char *text, size_t length) {
    size_t at = 0;
    while (at < length && text[at]) at++;
    if (at == length) return 0;
    while (at < length) if (text[at++]) return 0;
    return 1;
}

static int paths(const char *name, const char *version, char *out) {
    if (!valid_name(name) || (version && !valid_version(version))) return -22;
    int size = version ? vibe_snprintf(out, PATH_BYTES, INSTALL_ROOT "/%s/%s", name, version)
                       : vibe_snprintf(out, PATH_BYTES, INSTALL_ROOT "/%s", name);
    return size < 0 || (unsigned)size >= PATH_BYTES ? -36 : 0;
}

static int active_path(const char *name, char *out) {
    if (!valid_name(name)) return -22;
    int size = vibe_snprintf(out, PATH_BYTES, INSTALL_ROOT "/%s/active", name);
    return size < 0 || (unsigned)size >= PATH_BYTES ? -36 : 0;
}

static int fs_error(long result) { return result < 0 ? -vibe_errno : 0; }

static int metadata(const char *path, unsigned type, struct vm_stat *stat) {
    if (vibe_lstat(path, stat)) return -vibe_errno;
    return (stat->mode & MODE_MASK) == type ? 0 : -22;
}

static int mkdir_checked(const char *path, int create) {
    struct vm_stat stat;
    if (create && !vibe_mkdir(path)) return 0;
    if (create && vibe_errno != 17) return -vibe_errno;
    return metadata(path, MODE_DIRECTORY, &stat);
}

static int read_exact(unsigned descriptor, void *target, size_t bytes) {
    uint8_t *next = target;
    while (bytes) {
        long n = vibe_read(descriptor, next, bytes);
        if (n < 0) return -vibe_errno;
        if (!n) return -74;
        next += n;
        bytes -= (size_t)n;
    }
    return 0;
}

static int read_eof(unsigned descriptor) {
    unsigned char extra;
    long n = vibe_read(descriptor, &extra, 1);
    return n > 0 ? -74 : fs_error(n);
}

static int validate_signature(const struct update_envelope *envelope, const uint8_t key[32],
                              const uint8_t digest[32]) {
    static const char domain[] = "VibeMach/VibeUpdate/v1";
    uint8_t message[sizeof(domain) + 32];
    memcpy(message, domain, sizeof(domain));
    memcpy(message + sizeof(domain), digest, 32);
    return crypto_ed25519_check(envelope->signature, key, message, sizeof(message)) ? -129 : 0;
}

#include "pkg-v2.h"
static int package_payload_ok(const struct package *p){return p->header.format==2?p2_validate(p):p2_elf(p->payload,p->header.payload_bytes);}
static int load_package(const char *path, struct package *package, const uint8_t *key) {
    long handle = vibe_open(path, VM_O_READ);
    if (handle < 0) return -vibe_errno;
    unsigned fd = (unsigned)handle;
    struct package_header *header = &package->header;
    struct update_envelope envelope;
    int result = 0;
    if (key) {
        result = read_exact(fd, &envelope, sizeof(envelope));
        if (!result && (memcmp(envelope.magic, "VUPD", 4) || envelope.version != 1)) result = -74;
    }
    if (!result) result = read_exact(fd, header, sizeof(*header));
    if (!result && (memcmp(header->magic, "VPKG", 4) || (header->format==2 ? !p2_header(header) : (header->format!=1 || header->reserved || header->payload_bytes < sizeof(NmElf64Ehdr) || header->payload_bytes > NM_IMAGE)) ||
                    !canonical_field(header->name, sizeof(header->name)) || !valid_name(header->name) ||
                    !canonical_field(header->version, sizeof(header->version)) || !valid_version(header->version)))
        result = -74;
    if (!result) {
        package->mapped = (header->payload_bytes + NM_PG - 1) & ~(size_t)(NM_PG - 1);
        package->payload = vibe_map_any(package->mapped);
        if (!package->payload) result = -vibe_errno;
        /* File reads require resident destination pages. */
        else memset(package->payload, 0, package->mapped);
    }
    if (!result) result = read_exact(fd, package->payload, header->payload_bytes);
    if (!result) result = read_eof(fd);
    vibe_close(fd);
    if (result) return result;

    struct pkg_sha256 hash;
    uint8_t digest[32];
    pkg_sha_init(&hash);
    pkg_sha_add(&hash, header, offsetof(struct package_header, digest));
    pkg_sha_add(&hash, package->payload, header->payload_bytes);
    pkg_sha_finish(&hash, digest);
    if (memcmp(digest, header->digest, sizeof(digest))) return -84;
    if (key) {
        result = validate_signature(&envelope, key, digest);
        if (result) return result;
    }
    return package_payload_ok(package);
}

static int read_public_key(const char *path, uint8_t key[32]) {
    long fd = vibe_open(path ? path : "/etc/vibeup.pub", VM_O_READ);
    if (fd < 0 && !path && vibe_errno == 2) fd = vibe_open("/boot/vibeup.pub", VM_O_READ);
    if (fd < 0) return -vibe_errno;
    int result = read_exact((unsigned)fd, key, 32);
    if (!result) result = read_eof((unsigned)fd);
    vibe_close((unsigned)fd);
    if (result) return result;
    unsigned nonzero = 0;
    for (unsigned i = 0; i < 32; i++) nonzero |= key[i];
    return nonzero ? 0 : -129;
}

static int verify_installed(const char *path, const struct package *package) {
    struct vm_stat stat;
    int result = metadata(path, MODE_FILE, &stat);
    if (result) return result;
    if (stat.size != package->header.payload_bytes) return -17;
    long fd = vibe_open(path, VM_O_READ);
    if (fd < 0) return -vibe_errno;
    unsigned char data[4096];
    const uint8_t *expected = package->payload;
    size_t left = (size_t)stat.size;
    while (!result && left) {
        size_t span = left < sizeof(data) ? left : sizeof(data);
        result = read_exact((unsigned)fd, data, span);
        if (!result && memcmp(data, expected, span)) result = -17;
        left -= span;
        expected += span;
    }
    if (!result) result = read_eof((unsigned)fd);
    vibe_close((unsigned)fd);
    return result;
}

static int read_active(const char *name, char version[VERSION_LIMIT + 1]) {
    char path[PATH_BYTES];
    struct vm_stat stat;
    int result = active_path(name, path);
    if (!result) result = metadata(path, MODE_FILE, &stat);
    if (result) return result;
    if (!stat.size || stat.size > VERSION_LIMIT) return -74;
    long fd = vibe_open(path, VM_O_READ);
    if (fd < 0) return -vibe_errno;
    result = read_exact((unsigned)fd, version, (size_t)stat.size);
    if (!result) result = read_eof((unsigned)fd);
    vibe_close((unsigned)fd);
    version[stat.size] = 0;
    if (!result && (strlen(version) != stat.size || !valid_version(version))) return -74;
    return result;
}

static int save_active(const char *name, const char *version) {
    char path[PATH_BYTES];
    struct vm_stat stat;
    int result = active_path(name, path);
    if (result) return result;
    int present = metadata(path, MODE_FILE, &stat);
    if (present == -2) {
        result = fs_error(vibe_create(path, version, strlen(version)));
        if (result != -17) return result;
        present = metadata(path, MODE_FILE, &stat);
    }
    if (present) return present;
    return fs_error(vibe_replace_file(path, version, strlen(version)));
}

#include "pkg-v2-fs.h"
#include "pkg-v3.h"
static int install(const struct package *package) {
    if(package->header.format==2)return p2_install(package);
    const struct package_header *header = &package->header;
    char folder[PATH_BYTES], exe[PATH_BYTES];
    int result = paths(header->name, 0, folder);
    if (!result) result = paths(header->name, header->version, exe);
    if (!result) result = mkdir_checked(INSTALL_ROOT, 1);
    if (!result) result = mkdir_checked(folder, 1);
    if (result) return result;
    result = fs_error(vibe_create(exe, package->payload, header->payload_bytes));
    if (result == -17) result = verify_installed(exe, package);
    if (result) return result;
    return save_active(header->name, header->version);
}

static int activate(const char *name, const char *version) {
    char folder[PATH_BYTES], exe[PATH_BYTES];
    struct vm_stat stat;
    int result = paths(name, 0, folder);
    if (!result) result = paths(name, version, exe);
    if (!result) result = mkdir_checked(INSTALL_ROOT, 0);
    if (!result) result = mkdir_checked(folder, 0);
    (void)stat;
    if (!result) result = p3_resolve(name,version,exe,0);
    return result ? result : save_active(name, version);
}

static int list(void) {
    int result = mkdir_checked(INSTALL_ROOT, 0);
    if (result == -2) return 0;
    if (result) return result;
    long fd = vibe_open(INSTALL_ROOT, VM_O_READ);
    if (fd < 0) return -vibe_errno;
    char name[PATH_BYTES], version[VERSION_LIMIT + 1];
    long length;
    while ((length = vibe_readdir((unsigned)fd, name, sizeof(name))) > 0)
        if (valid_name(name) && !read_active(name, version)) vibe_printf("%s %s\n", name, version);
    result = fs_error(length);
    vibe_close((unsigned)fd);
    return result;
}

static int run(const char *name, char **args, char **envp) {
    char folder[PATH_BYTES], exe[PATH_BYTES], version[VERSION_LIMIT + 1];
    int result = paths(name, 0, folder);
    if (!result) result = mkdir_checked(INSTALL_ROOT, 0);
    if (!result) result = mkdir_checked(folder, 0);
    if (!result) result = read_active(name, version);
    if (!result) result = p3_resolve(name, version, exe,0);
    if (result) return result;
    if (!exe[0]) return -8;
    args[0] = exe;
    long child = vibe_spawn(exe, args, envp);
    if (child < 0) return -vibe_errno;
    long status = vibe_wait(child);
    return status < 0 ? -vibe_errno : (int)status;
}

#include "pkg-fetch.h"
static int fetch_install(const char *ip,const char *porttext,const char *name,const char *version){unsigned port;if(!valid_name(name)||!valid_version(version)||pf_decimal(porttext,65535,&port)||!port)return -22;uint8_t key[32];int rc=read_public_key("/disk/pkg-key.pub",key);if(rc)return rc;size_t mapped=(PF_MAX+NM_PG-1)&~(size_t)(NM_PG-1);uint8_t *body=vibe_map_any(mapped);if(!body)return -vibe_errno;memset(body,0,mapped);unsigned len=0;rc=pf_receive(ip,port,name,version,body,&len);struct package pkg={0};struct update_envelope envelope;struct package_header *header=&pkg.header;if(!rc){if(len<sizeof(envelope)+sizeof(*header)){rc=-74;goto done;}memcpy(&envelope,body,sizeof(envelope));memcpy(header,body+sizeof(envelope),sizeof(*header));if(memcmp(envelope.magic,"VUPD",4)||envelope.version!=1||memcmp(header->magic,"VPKG",4)||(header->format==2?!p2_header(header):(header->format!=1||header->reserved||header->payload_bytes<sizeof(NmElf64Ehdr)||header->payload_bytes>NM_IMAGE))||header->payload_bytes!=len-sizeof(envelope)-sizeof(*header)||!canonical_field(header->name,sizeof(header->name))||!canonical_field(header->version,sizeof(header->version))||strcmp(header->name,name)||strcmp(header->version,version)){rc=-74;goto done;}pkg.payload=body+sizeof(envelope)+sizeof(*header);struct pkg_sha256 hash;uint8_t digest[32];pkg_sha_init(&hash);pkg_sha_add(&hash,header,offsetof(struct package_header,digest));pkg_sha_add(&hash,pkg.payload,header->payload_bytes);pkg_sha_finish(&hash,digest);if(memcmp(digest,header->digest,32)){rc=-84;goto done;}rc=validate_signature(&envelope,key,digest);if(rc)goto done;/* nm_elf_plan requires an 8-byte aligned ELF: header+envelope=168. */rc=package_payload_ok(&pkg);if(rc)goto done;rc=install(&pkg);if(!rc)vibe_printf("[VIBEPKG] fetched and verified signed %s %s\n",name,version);}
 done:vibe_unmap(body,mapped);return rc;}
int main(int argc, char **argv, char **envp) {
    int result = -22;
    if(argc>=3&&!strcmp(argv[1],"build3")){result=p3_native_build(argc,argv);}
    else if(argc>=3&&!strcmp(argv[1],"build")){result=p2_build(argc,argv);}
    else if(argc==3&&!strcmp(argv[1],"info")){char v[16],exe[64];result=read_active(argv[2],v);if(!result){vibe_printf("%s %s\n",argv[2],v);result=p3_resolve(argv[2],v,exe,1);}}
    else if(argc==3&&!strcmp(argv[1],"remove")){result=p2_remove(argv[2]);}
    else if(argc==6&&!strcmp(argv[1],"fetch")){result=fetch_install(argv[2],argv[3],argv[4],argv[5]);}
    else if(argc==3&&!strcmp(argv[1],"install-tree")){result=p3_command(argv[2],0,1,1);}
    else if(argc==3&&(!strcmp(argv[1],"install")||!strcmp(argv[1],"verify"))&&p3_is_archive(argv[2],0)){result=p3_command(argv[2],0,!strcmp(argv[1],"install"),0);}
    else if((argc==3||argc==4)&&(!strcmp(argv[1],"apply-tree")||((!strcmp(argv[1],"apply")||!strcmp(argv[1],"verify-update"))&&p3_is_archive(argv[2],1)))){uint8_t key[32];result=read_public_key(argc==4?argv[3]:0,key);if(!result)result=p3_command(argv[2],key,strcmp(argv[1],"verify-update")!=0,!strcmp(argv[1],"apply-tree"));}
    else if (argc == 3 && (!strcmp(argv[1], "install") || !strcmp(argv[1], "verify"))) {
        struct package package = {0};
        result = load_package(argv[2], &package, 0);
        int installing = !strcmp(argv[1], "install");
        if (!result && installing) result = install(&package);
        if (!result && installing) vibe_printf("[VIBEPKG] local unsigned package explicitly installed\n");
        if (!result)
            vibe_printf("[VIBEPKG] %s %s %s\n", installing ? "installed" : "verified",
                        package.header.name, package.header.version);
        if (package.payload) vibe_unmap(package.payload, package.mapped);
    } else if ((argc == 3 || argc == 4) &&
               (!strcmp(argv[1], "apply") || !strcmp(argv[1], "verify-update"))) {
        struct package package = {0};
        uint8_t key[32];
        result = read_public_key(argc == 4 ? argv[3] : 0, key);
        if (!result) result = load_package(argv[2], &package, key);
        int applying = !strcmp(argv[1], "apply");
        if (!result && applying) result = install(&package);
        if (!result)
            vibe_printf("[VIBEUPDATE] %s signed %s %s\n", applying ? "applied" : "verified",
                        package.header.name, package.header.version);
        if (package.payload) vibe_unmap(package.payload, package.mapped);
    } else if (argc == 4 && (!strcmp(argv[1], "activate") || !strcmp(argv[1], "rollback"))) {
        result = activate(argv[2], argv[3]);
        if (!result) vibe_printf("[VIBEPKG] activated %s %s\n", argv[2], argv[3]);
    } else if (argc >= 3 && !strcmp(argv[1], "run")) {
        result = run(argv[2], argv + 2, envp);
    } else if (argc == 2 && !strcmp(argv[1], "list")) {
        result = list();
    } else {
        vibe_printf("vpkg build|build3 NAME --version V [--exe ELF] [--add PATH=FILE] [--output FILE]\n        build3 also accepts --requires NAME=VERSION and --data-only\n");
        vibe_printf("vpkg install|install-tree|verify FILE, info|remove NAME, rollback|activate NAME VERSION, list, run NAME [ARG ...]\n");
        vibe_printf("       vibeupdate apply|apply-tree|verify-update FILE [PUBLIC_KEY]\n");
        vibe_printf("       vibepkg fetch IPv4 PORT NAME VERSION (signed; trust /disk/pkg-key.pub)\n");
    }
    if (result == -129) vibe_printf("[VIBEUPDATE] signature or public key rejected\n");
    else if (result == -84) vibe_printf("[VIBEPKG] checksum mismatch\n");
    else if (result < 0) vibe_printf("[VIBEPKG] error %d\n", result);
    return result < 0 ? 1 : result;
}
