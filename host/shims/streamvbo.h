#ifndef FASTFIVE_STREAMVBO_H
#define FASTFIVE_STREAMVBO_H

void fastfive_sv_init(void *(*real)(const char *core, const char *ext));
void *fastfive_sv_wrap(const char *name);
void fastfive_sv_array_buffer_unbound(void);
void fastfive_sv_frame(unsigned frame);

#endif
