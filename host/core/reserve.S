#ifdef _WIN32
#include "layout.h"

    .section .gameimg,"bwx"
    .globl _fastfive_reserve_start
    .globl _fastfive_reserve_end
_fastfive_reserve_start:
    .space FASTFIVE_RESERVE_END - FASTFIVE_RESERVE_START
_fastfive_reserve_end:
#else
    .section .note.GNU-stack,"",@progbits
#endif
