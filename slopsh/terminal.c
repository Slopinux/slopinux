#include "shell.h"

#include <sys/ioctl.h>
#include <termios.h>

int sh_is_terminal(int fd)
{
    struct termios modes;
    return tcgetattr(fd, &modes) == 0;
}

unsigned sh_terminal_columns(void)
{
    struct winsize size;
    if (ioctl(2, TIOCGWINSZ, &size) < 0 || size.ws_col == 0)
        return 80;                    /* serial console with no reported size */
    return size.ws_col;
}
