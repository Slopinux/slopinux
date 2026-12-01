/* Original Slopinux process entry point for the toolchain probe.
 *
 * The kernel enters here with %rsp -> [argc][argv...][NULL][envp...][NULL][auxv...].
 * This file proves that Slopinux supplies its own entry point; sloplibc will get the
 * production version of this code in Stage 1.
 */

        .section .text
        .globl _start
        .type _start, @function
_start:
        xor     %rbp, %rbp              /* mark the innermost stack frame */
        mov     (%rsp), %rdi            /* argc */
        lea     8(%rsp), %rsi           /* argv */
        and     $-16, %rsp              /* SysV: 16-byte alignment before call */
        call    probe_main
        mov     %eax, %edi              /* exit status */
        mov     $60, %eax               /* x86_64 SYS_exit */
        syscall
        hlt                             /* unreachable */
        .size _start, . - _start

        .section .note.GNU-stack, "", @progbits
