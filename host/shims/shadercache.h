#ifndef FASTFIVE_SHADERCACHE_H
#define FASTFIVE_SHADERCACHE_H

#include <stddef.h>

void fastfive_sc_init(void *(*real)(const char *core, const char *ext));
void *fastfive_sc_wrap(const char *name);
void fastfive_sc_source(GLuint shader, const char *src, size_t len);
int fastfive_sc_compile(GLuint shader, void(APIENTRY *compile)(GLuint));
void fastfive_sc_link(GLuint program, void(APIENTRY *link)(GLuint));
void fastfive_sc_frame(void);
void fastfive_sc_report(void);
void fastfive_sc_set_enabled(int on);
void fastfive_sc_reload(void);

#endif
