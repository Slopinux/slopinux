/*
 * slophello: the first Slopinux program (Stage 1).
 *
 * Run normally it prints the Slopinux banner to stdout and exits 0. With --fail it
 * prints the same banner and exits 1, which proves exit-code handling. When the kernel
 * runs it as PID 1 from the initramfs it powers the machine off after printing.
 */

#include <stddef.h>
#include <sys/reboot.h>
#include <unistd.h>

static const char banner[] = "Slopinux slophello: boot ok\n";

static int is_flag(const char *arg, const char *flag)
{
    size_t i = 0;

    while (flag[i] != '\0') {
        if (arg[i] != flag[i])
            return 0;
        i++;
    }
    return arg[i] == '\0';
}

int main(int argc, char **argv)
{
    int status = 0;

    if (argc > 1 && is_flag(argv[1], "--fail"))
        status = 1;

    if (write(1, banner, sizeof banner - 1) != (ssize_t)(sizeof banner - 1))
        return 1;

    if (getpid() == 1) {
        if (slop_reboot(SLOP_REBOOT_POWER_OFF) != 0)
            return 1;
    }
    return status;
}
