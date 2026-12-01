/*
 * Slopinux raw syscall entry point (x86_64 SysV calling convention).
 *
 * long slop_syscall6(long number, long a1, long a2, long a3, long a4, long a5, long a6)
 *
 * Shuffles the C arguments into the kernel's registers, executes syscall and returns
 * the kernel result (negative errno on error).
 */

        .section .text
        .globl slop_syscall6
        .type slop_syscall6, @function
slop_syscall6:
        movq    %rdi, %rax              /* syscall number */
        movq    %rsi, %rdi              /* a1 */
        movq    %rdx, %rsi              /* a2 */
        movq    %rcx, %rdx              /* a3 */
        movq    %r8, %r10               /* a4 */
        movq    %r9, %r8                /* a5 */
        movq    8(%rsp), %r9            /* a6: first stack argument */
        syscall
        ret
        .size slop_syscall6, . - slop_syscall6

        .section .note.GNU-stack, "", @progbits
