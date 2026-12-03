#ifdef _WIN32
#define SYM(x) _##x
#else
#define SYM(x) x
#endif
    .text
    .globl SYM(fastfive_missing_entry)
SYM(fastfive_missing_entry):
    call SYM(fastfive_missing_import)
    ud2
#ifndef _WIN32
    .section .note.GNU-stack,"",@progbits
#endif
