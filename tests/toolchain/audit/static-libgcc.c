/* Known-bad audit case: a statically linked host program.
 * The 128-bit division makes the compiler call into libgcc, and -static pulls in the
 * host CRT objects and libc.a. The audit must reject it. */
volatile unsigned __int128 numerator = 1;
volatile unsigned __int128 denominator = 3;

int main(void)
{
    return (int)(numerator / denominator);
}
