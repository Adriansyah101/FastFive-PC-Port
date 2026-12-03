#ifndef FASTFIVE_IMAGE_H
#define FASTFIVE_IMAGE_H

#include <stddef.h>
#include <stdint.h>

#include "macho.h"

typedef struct {
    uint32_t addr;
    uint8_t kind, reg;
    uint16_t pad;
} fastfive_pt_patch;

enum { FASTFIVE_PT_REL32_OUT = 1, FASTFIVE_PT_PIC_POP, FASTFIVE_PT_REL32_IN, FASTFIVE_PT_PTR_IN };

typedef struct {
    uint32_t macho_size, text_crc32, low_start, low_end, npatch;
    const fastfive_pt_patch *patch;
} fastfive_pt;

typedef struct {
    uint32_t mapped_bytes, copied_low_bytes;
    uint32_t applied[5];
} image_stats;

uint32_t crc32_bytes(const void *p, size_t n);
int fastfive_pt_parse(fastfive_pt *t, const uint8_t *data, uint32_t size, const macho *m, char *err, size_t errsz);
int image_copy(const macho *m, const fastfive_pt *t, image_stats *st, char *err, size_t errsz);
uint32_t image_compare(const macho *m, const fastfive_pt *t);
int image_patch(const macho *m, const fastfive_pt *t, image_stats *st, char *err, size_t errsz);
uint32_t image_code_addr(const fastfive_pt *t, uint32_t addr);

#endif
