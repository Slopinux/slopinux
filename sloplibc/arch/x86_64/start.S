/*
 * Slopinux x86_64 process entry point.
 *
 * The kernel enters here with %rsp -> [argc][argv...][NULL][envp...][NULL][auxv...].
 * The initial pointers are captured before the stack is aligned, then the C startup
 * routine takes over (envp, environ and auxv setup, then main).
 */

        .section .text
        .globl _start
        .type _start, @function
_start:
        xor     %rbp, %rbp              /* mark the innermost stack frame */
        mov     (%rsp), %rdi            /* argc */
        lea     8(%rsp), %rsi           /* argv */
        lea     16(%rsp,%rdi,8), %rdx   /* envp = argv + argc + 1 */
        and     $-16, %rsp              /* SysV: 16-byte alignment before call */
        call    slop_start_main
        hlt                             /* slop_start_main never returns */
        .size _start, . - _start

        .section .note.GNU-stack, "", @progbits
