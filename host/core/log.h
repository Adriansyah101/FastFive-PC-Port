#ifndef FASTFIVE_LOG_H
#define FASTFIVE_LOG_H

#include <stddef.h>

#ifdef FASTFIVE_RELEASE
#define FASTFIVE_DEV 0
#else
#define FASTFIVE_DEV 1
#endif

void log_open(const char *path);
void log_discard(void);
void log_hide_path(const char *path, const char *tag);
void fastfive_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void fastfive_logfile(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void log_close(void);
void fastfive_fatal(int code, const char *fmt, ...) __attribute__((format(printf, 2, 3), noreturn));
struct _EXCEPTION_POINTERS;
void fastfive_dump_arm(const char *path);
void fastfive_dump_note(struct _EXCEPTION_POINTERS *ep);
int fastfive_dump_write(void);
int fastfive_dump_is_writer(void);
void log_scrub_bytes(unsigned char *d, size_t n);
#ifdef _WIN32
void log_scrub_names(unsigned char *d, size_t n);
#endif

#endif
