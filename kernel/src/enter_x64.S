#ifdef __x86_64__
// void pn_enter(const uint64_t regs[7]);  rcx, rdx, r8, r9, rbp, rsp, rip
// Loads what Windows' code begins with and jumps to it. The processor's control words are those of a new thread on Windows.
    .text
    .global pn_enter
    .type pn_enter, @function
    .p2align 4
pn_enter:
    fninit
    pushq   $0x27F
    fldcw   (%rsp)
    movl    $0x1F80, (%rsp)
    ldmxcsr (%rsp)
    cld
    movq    %rdi, %rax
    movq    0(%rax), %rcx
    movq    8(%rax), %rdx
    movq    16(%rax), %r8
    movq    24(%rax), %r9
    movq    32(%rax), %rbp
    movq    40(%rax), %rsp
    movq    48(%rax), %rax
    xorl    %ebx, %ebx
    xorl    %esi, %esi
    xorl    %edi, %edi
    xorl    %r12d, %r12d
    xorl    %r13d, %r13d
    xorl    %r14d, %r14d
    xorl    %r15d, %r15d
    jmpq    *%rax
    .size pn_enter, .-pn_enter

    .section .note.GNU-stack,"",@progbits
#endif
