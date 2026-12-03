#include "shell.h"

#include "slop_syscall.h"

/* Linux x86_64 ioctl(2) TCGETS ABI (kernel termios, not userspace termios). */
#define X86_64_SYS_IOCTL 16L
#define X86_64_TCGETS 0x5401L

int sh_is_terminal(int fd)
{
    unsigned int termios_words[9];     /* TCGETS writes 36 bytes on x86_64 */

    return slop_syscall3(X86_64_SYS_IOCTL, fd, X86_64_TCGETS, (long)termios_words) == 0;
}
