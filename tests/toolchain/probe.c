/* Freestanding toolchain probe (ROADMAP Stage 0 #4).
 *
 * Built with the production flags and a bare `syscall`; it exercises the compiler and
 * linker without any host header, CRT, libc or libgcc. `make toolchain-check` builds it,
 * runs the ELF audit on it and compares two runs byte for byte.
 *
 * This is a build-time test fixture, not a Slopinux runtime component.
 */

typedef unsigned long usize;

static long sys_write(int fd, const void *buf, usize len)
{
    long ret;
    __asm__ volatile ("syscall"
                      : "=a" (ret)
                      : "a" (1L), "D" ((long)fd), "S" (buf), "d" (len)
                      : "rcx", "r11", "memory");
    return ret;
}

int probe_main(long argc, char **argv)
{
    static const char banner[] = "slopinux toolchain probe: ok\n";

    (void)argc;
    (void)argv;

    if (sys_write(1, banner, sizeof banner - 1) != (long)(sizeof banner - 1))
        return 1;
    return 0;
}
