#ifdef _WIN32
#define SYM(x) _##x
#define ALIGN_CALL(n)
#define POP_ARGS(n) addl $n, %esp
#else
#define SYM(x) x
#define ALIGN_CALL(n) subl $(12 - (n)) & 15, %esp
#define POP_ARGS(n) addl $(n) + ((12 - (n)) & 15), %esp
#endif
    .text
    .globl SYM(fastfive_objc_msgSend)
SYM(fastfive_objc_msgSend):
    movl    4(%esp), %eax
    movl    8(%esp), %edx
    ALIGN_CALL(8)
    pushl   %edx
    pushl   %eax
    call    SYM(fastfive_objc_lookup)
    POP_ARGS(8)
    testl   %eax, %eax
    jz      1f
    jmp     *%eax
1:
    xorl    %eax, %eax
    ret

    .globl SYM(fastfive_objc_msgSend_fpret)
SYM(fastfive_objc_msgSend_fpret):
    movl    4(%esp), %eax
    movl    8(%esp), %edx
    ALIGN_CALL(8)
    pushl   %edx
    pushl   %eax
    call    SYM(fastfive_objc_lookup)
    POP_ARGS(8)
    testl   %eax, %eax
    jz      3f
    jmp     *%eax
3:
    fldz
    ret

    .globl SYM(fastfive_objc_msgSendSuper)
SYM(fastfive_objc_msgSendSuper):
    movl    4(%esp), %eax
    movl    8(%esp), %edx
    ALIGN_CALL(8)
    pushl   %edx
    pushl   %eax
    call    SYM(fastfive_objc_super_lookup)
    POP_ARGS(8)
    testl   %eax, %eax
    jz      2f
    movl    4(%esp), %ecx
    movl    (%ecx), %ecx
    movl    %ecx, 4(%esp)
    jmp     *%eax
2:
    xorl    %eax, %eax
    ret

    .globl SYM(fastfive_objc_msgSend_stret)
SYM(fastfive_objc_msgSend_stret):
    movl    8(%esp), %eax
    movl    12(%esp), %edx
    ALIGN_CALL(8)
    pushl   %edx
    pushl   %eax
    call    SYM(fastfive_objc_stret_lookup)
    POP_ARGS(8)
    testl   %eax, %eax
    jz      4f
    jmp     *%eax
4:
    ret

#ifdef _WIN32
    .globl _fastfive_gl_forward
_fastfive_gl_forward:
    pushl   %ebp
    movl    %esp, %ebp
    pushl   %esi
    pushl   %edi
    pushl   %ebx
    movl    %eax, %ebx
    subl    $64, %esp
    leal    8(%ebp), %esi
    movl    %esp, %edi
    movl    $16, %ecx
    rep     movsl
    call    *%ebx
    leal    -12(%ebp), %esp
    popl    %ebx
    popl    %edi
    popl    %esi
    popl    %ebp
    ret
#endif

    .globl SYM(fastfive_gl_lazy)
SYM(fastfive_gl_lazy):
    movl    (%eax), %edx
    testl   %edx, %edx
    jnz     5f
    ALIGN_CALL(4)
    pushl   %eax
    call    SYM(fastfive_gl_lookup)
#ifdef _WIN32
    popl    %ecx
#else
    POP_ARGS(4)
#endif
    movl    %eax, %edx
5:
    testl   %edx, %edx
    jz      6f
#ifdef _WIN32
    movl    %edx, %eax
    jmp     _fastfive_gl_forward
#else
    jmp     *%edx
#endif
6:
    xorl    %eax, %eax
    ret

    .globl SYM(fastfive_oss_str)
SYM(fastfive_oss_str):
    movl    8(%esp), %eax
    ALIGN_CALL(4)
    pushl   %eax
    call    SYM(oss_str_impl)
    POP_ARGS(4)
    movl    4(%esp), %edx
    movl    %eax, (%edx)
    movl    %edx, %eax
    ret     $4

    .globl SYM(fastfive_str_substr)
SYM(fastfive_str_substr):
    movl    16(%esp), %eax
    movl    12(%esp), %ecx
    movl    8(%esp), %edx
    ALIGN_CALL(12)
    pushl   %eax
    pushl   %ecx
    pushl   %edx
    call    SYM(str_substr_impl)
    POP_ARGS(12)
    movl    4(%esp), %edx
    movl    %eax, (%edx)
    movl    %edx, %eax
    ret     $4

    .globl SYM(fastfive_woss_str)
SYM(fastfive_woss_str):
    movl    8(%esp), %eax
    ALIGN_CALL(4)
    pushl   %eax
    call    SYM(woss_str_impl)
    POP_ARGS(4)
    movl    4(%esp), %edx
    movl    %eax, (%edx)
    movl    %edx, %eax
    ret     $4

    .globl SYM(fastfive_tellg)
SYM(fastfive_tellg):
    movl    8(%esp), %eax
    movl    4(%esp), %edx
    ALIGN_CALL(8)
    pushl   %eax
    pushl   %edx
    call    SYM(tellg_impl)
    POP_ARGS(8)
    movl    4(%esp), %eax
    ret     $4

    .globl SYM(fastfive_setjmp)
SYM(fastfive_setjmp):
    movl    4(%esp), %eax
    movl    %ebx, 0(%eax)
    movl    %esi, 4(%eax)
    movl    %edi, 8(%eax)
    movl    %ebp, 12(%eax)
    leal    4(%esp), %ecx
    movl    %ecx, 16(%eax)
    movl    (%esp), %ecx
    movl    %ecx, 20(%eax)
    xorl    %eax, %eax
    ret

    .globl SYM(fastfive_longjmp)
SYM(fastfive_longjmp):
    movl    4(%esp), %edx
    movl    8(%esp), %eax
    testl   %eax, %eax
    jnz     7f
    incl    %eax
7:
    movl    0(%edx), %ebx
    movl    4(%edx), %esi
    movl    8(%edx), %edi
    movl    12(%edx), %ebp
    movl    16(%edx), %esp
    movl    20(%edx), %ecx
    jmp     *%ecx
#ifndef _WIN32
    .section .note.GNU-stack,"",@progbits
#endif
