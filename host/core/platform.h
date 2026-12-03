#ifndef FASTFIVE_PLATFORM_H
#define FASTFIVE_PLATFORM_H

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define FASTFIVE_PATH_MAX 1024

#ifdef _WIN32
#define FASTFIVE_SEP "\\"
#define FASTFIVE_PLATFORM_NAME "Win32"
#define FASTFIVE_PLATFORM_OS "Windows"
#define FASTFIVE_EXE_SUFFIX ".exe"
#else
#include <strings.h>
#define FASTFIVE_SEP "/"
#define FASTFIVE_PLATFORM_NAME "Linux"
#define FASTFIVE_PLATFORM_OS "Linux"
#define FASTFIVE_EXE_SUFFIX ""
#define __cdecl
#define _stricmp strcasecmp
#define _strnicmp strncasecmp
#define _strdup strdup
#endif

#define FASTFIVE_ASM_STR_(x) #x
#define FASTFIVE_ASM_STR(x) FASTFIVE_ASM_STR_(x)
#define FASTFIVE_ASM_SYM(name) FASTFIVE_ASM_STR(__USER_LABEL_PREFIX__) #name

int fastfive_main(int argc, char **argv);

void fastfive_exe_dir(char *out, size_t n);
FILE *fastfive_fopen(const char *path, const char *mode);
int fastfive_mkdir(const char *path);
int fastfive_remove(const char *path);
int fastfive_rename(const char *from, const char *to);
int fastfive_replace(const char *from, const char *to);
int fastfive_is_file(const char *path);
int fastfive_full_path(const char *path, char *out, size_t n);
unsigned long fastfive_last_error(void);

enum { FASTFIVE_PROT_NONE, FASTFIVE_PROT_R, FASTFIVE_PROT_RW, FASTFIVE_PROT_RX };
int fastfive_protect(uint32_t addr, uint32_t size, int prot);
int fastfive_readable(const void *p, size_t n);
void fastfive_secure_zero(void *p, size_t n);
int fastfive_module_of(uint32_t addr, char *name, size_t n, uint32_t *base);

uint32_t fastfive_thread_id(void);
int fastfive_thread_run(void (*fn)(void), int wait);
void fastfive_sleep_forever(void) __attribute__((noreturn));
void fastfive_exit(int code) __attribute__((noreturn));

void fastfive_alert(const char *text, int on_top);
void fastfive_release_cursor(void);

void fastfive_platform_early(void);
const char *fastfive_dpi_mode(void);
void fastfive_platform_log_start(void);
typedef int (*fastfive_check_fn)(int ok, const char *fmt, ...);
void fastfive_platform_address_space(fastfive_check_fn check);

#endif
