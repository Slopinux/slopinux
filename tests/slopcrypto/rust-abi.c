/* The C half of tests/slopcrypto/rust-test.rs: the layouts as slopcrypto.h has them. */
#include <slopcrypto.h>
#include <stddef.h>

/* Access by index so a shorter table on either side cannot cause an overread. */
size_t rust_abi_value(size_t index)
{
    static const size_t values[] = {
        sizeof(slop_sha256_ctx), _Alignof(slop_sha256_ctx),
        offsetof(slop_sha256_ctx, state), offsetof(slop_sha256_ctx, bit_length),
        offsetof(slop_sha256_ctx, block), offsetof(slop_sha256_ctx, used),
    };

    return index < sizeof values / sizeof values[0] ? values[index] : (size_t)-1;
}
