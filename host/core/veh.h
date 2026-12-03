#ifndef FASTFIVE_VEH_H
#define FASTFIVE_VEH_H

#include <stdint.h>

int veh_install(uint32_t code_lo, uint32_t code_hi);
int veh_selftest(void);
uint32_t veh_redirect_count(void);

void veh_note_init(uint32_t index, uint32_t addr);
void veh_clear_init(void);
void veh_note_main(uint32_t addr);

#ifndef _WIN32
void fastfive_dump_note_signal(int sig, const void *si, const void *uc);
#endif

typedef struct { uint32_t eip, eax, ecx, edx, ebx, esi, edi, ebp, esp; } fastfive_regs;
enum { FASTFIVE_ACCESS_READ, FASTFIVE_ACCESS_WRITE, FASTFIVE_ACCESS_EXEC };
void fault_set_low_range(uint32_t lo, uint32_t hi);
int fault_redirect(uint32_t eip, uint32_t *to);
const char *fault_where(uint32_t a);
const char *fault_access_name(int access);
void fault_report(const fastfive_regs *r, int access, uint32_t addr);
int fault_stop_note(void);

#endif
