/* Known-bad audit case: an ordinary dynamically linked host program.
 * Compiled by the host compiler with its default flags. The audit must reject it. */
int main(void)
{
    return 0;
}
