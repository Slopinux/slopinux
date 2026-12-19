#include "slop_syscall.h"

        .text
        .globl slop_sigreturn
        .type slop_sigreturn, @function
slop_sigreturn:
        /* The kernel expects rsp just past the handler's return address. */
        mov $SLOP_SYS_rt_sigreturn, %eax
        syscall
        ud2
        .size slop_sigreturn, . - slop_sigreturn
        .section .note.GNU-stack,"",@progbits
