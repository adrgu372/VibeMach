/* VibeMach native compiler: no runtime code execution or Linux runtime. */
#define TCC_TARGET_ARM64 1
#define TARGETOS_VibeMach 1
#define TCC_VERSION "0.9.28-vibemach"
#define CONFIG_TCC_STATIC 1
#define CONFIG_TCC_BACKTRACE 0
#define CONFIG_TCC_BCHECK 0
#define CONFIG_TCC_SEMLOCK 0
#define CONFIG_TCCDIR "/usr/include/vibecc"
#define CONFIG_TCC_SYSINCLUDEPATHS "/usr/include/vibecc"
#define CONFIG_TCC_LIBPATHS "/usr/include/vibecc"
#define CONFIG_TCC_CRTPREFIX "/usr/include/vibecc"
#define CONFIG_TCC_ELFINTERP ""
#define CONFIG_TCC_CROSSPREFIX ""
#define TCC_LIBTCC1 "libtcc1.a"
