#include "shell.h"

#include "slop_syscall.h"
#include <termios.h>

/* Linux x86_64 ioctl(2) ABI. */
#define X86_64_SYS_IOCTL 16L
#define X86_64_TIOCGWINSZ 0x5413L

int sh_is_terminal(int fd)
{
    struct termios modes;
    return tcgetattr(fd, &modes) == 0;
}

unsigned sh_terminal_columns(void)
{
    unsigned short size[4];            /* rows, columns, x pixels, y pixels */
    if (slop_syscall3(X86_64_SYS_IOCTL, 2, X86_64_TIOCGWINSZ, (long)size) < 0 ||
        size[1] == 0)
        return 80;                    /* serial console with no reported size */
    return size[1];
}
