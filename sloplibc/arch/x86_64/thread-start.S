/* clone changes %rsp in the child, so only the parent can return through
 * the original C frame. Child stack top is already aligned to 16 bytes. */
#include "slop_syscall.h"

        .text
        .globl slop_thread_clone
        .type slop_thread_clone, @function
slop_thread_clone:
        mov     %r8, %r9        /* preserve handle across syscall */
        mov     %rcx, %r8       /* new FS base */
        mov     %rdx, %r10      /* parent_tid and child_tid share one word */
        mov     $SLOP_SYS_clone, %eax
        syscall
        test    %rax, %rax
        jz      .Lchild
        ret
.Lchild:
        xor     %ebp, %ebp
        mov     %r9, %rdi
        call    slop_thread_run
        ud2
        .size slop_thread_clone, . - slop_thread_clone

        /* A detached thread has no joiner. Unmap TLS, then the current
         * stack, and exit without touching memory again. syscall clobbers
         * rcx and r11, so keep the stack length in r8. */
        .globl slop_thread_retire
        .type slop_thread_retire, @function
slop_thread_retire:
        mov     %rcx, %r8
        mov     $SLOP_SYS_munmap, %eax
        syscall
        test    %rax, %rax
        jnz     .Lfailed
        mov     %rdx, %rdi
        mov     %r8, %rsi
        mov     $SLOP_SYS_munmap, %eax
        syscall
        test    %rax, %rax
        jnz     .Lfailed
        xor     %edi, %edi
        mov     $SLOP_SYS_exit, %eax
        syscall
.Lfailed:
        mov     $134, %edi
        mov     $SLOP_SYS_exit_group, %eax
        syscall
        ud2
        .size slop_thread_retire, . - slop_thread_retire
        .section .note.GNU-stack, "", @progbits
