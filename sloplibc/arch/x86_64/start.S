/*
 * Slopinux x86_64 process entry point.
 *
 * The kernel enters here with %rsp -> [argc][argv...][NULL][envp...][NULL][auxv...].
 * argv is passed to main; envp/auxv parsing arrives with sloplibc in Stage 2.
 */

        .section .text
        .globl _start
        .type _start, @function
_start:
        xor     %rbp, %rbp              /* mark the innermost stack frame */
        mov     (%rsp), %rdi            /* argc */
        lea     8(%rsp), %rsi           /* argv */
        and     $-16, %rsp              /* SysV: 16-byte alignment before call */
        call    main
        mov     %eax, %edi              /* exit status from main */
        call    _exit
        hlt                             /* _exit never returns */
        .size _start, . - _start

        .section .note.GNU-stack, "", @progbits
