/* Regression case for the ELF audit (review finding on PR #1): readelf prints the
 * size of large symbols in hex (0x30d40 for this 200000-byte array). The audit must
 * still parse the line and report this defined host-runtime symbol. */
char __libc_huge[200000];

int main(void)
{
    return __libc_huge[0];
}
