#ifndef SLOPCRYPTO_RSA_H
#define SLOPCRYPTO_RSA_H

#include <stddef.h>

/* RSA signature verification with the reason for a failure (Stage 8 #13 part 2,
 * D-098); internal to slopcrypto, used white-box by slopcrypto-test. The public
 * functions in slopcrypto.h map these to EINVAL (the first five) or EBADMSG. */

enum rsa_padding { RSA_PKCS1_V15 = 1, RSA_PSS = 2 };

enum rsa_result {
    RSA_VALID = 0,
    RSA_BAD_ARGUMENT = -1,          /* a NULL pointer, unknown hash or padding */
    RSA_BAD_MODULUS_ENCODING = -2,  /* empty, or a leading zero byte */
    RSA_BAD_MODULUS_SIZE = -3,      /* outside SLOP_RSA_MIN/MAX_MODULUS_BITS */
    RSA_EVEN_MODULUS = -4,
    RSA_BAD_EXPONENT = -5,          /* not SLOP_RSA_PUBLIC_EXPONENT, minimally encoded */
    RSA_BAD_SIGNATURE_LENGTH = -6,  /* not exactly as long as the modulus */
    RSA_SIGNATURE_TOO_LARGE = -7,   /* signature representative >= modulus */
    RSA_MISMATCH = -8,              /* v1.5: encoding differs; PSS: H != H' */
    RSA_PSS_TOO_LARGE = -9,         /* m >= 256^emLen (only when emLen = k - 1) */
    RSA_PSS_TRAILER = -10,          /* last byte not 0xbc */
    RSA_PSS_TOP_BITS = -11,         /* the leftmost 8 emLen - emBits bits not zero */
    RSA_PSS_PADDING = -12,          /* PS not all zero or not followed by 0x01 */
};

enum rsa_result rsa_verify(enum rsa_padding padding, const unsigned char *modulus,
                           size_t modulus_length, const unsigned char *exponent,
                           size_t exponent_length, int hash, const void *message,
                           size_t length, const unsigned char *signature,
                           size_t signature_length);

#endif
