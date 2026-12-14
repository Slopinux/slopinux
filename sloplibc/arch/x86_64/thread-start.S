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
        xor     %edi, %edi
        mov     $SLOP_SYS_exit, %eax   /* exit this thread only */
        syscall
        ud2
        .size slop_thread_clone, . - slop_thread_clone
        .section .note.GNU-stack, "", @progbits
