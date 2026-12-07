#!/usr/bin/env python3
"""Generate tests/slopcrypto/tls-cases.h: TLS primitive cross-checks.

Usage: gen-tls-cases.py > tests/slopcrypto/tls-cases.h

Results of independent implementations for fixed pseudo-random inputs, so slopcrypto
can be compared byte for byte beyond the published vectors:
- AES-128-GCM and ChaCha20-Poly1305 (OpenSSL's libcrypto, called through ctypes) with
  every combination of text and AAD lengths below, including AAD only, an empty text
  and lengths that are not whole blocks;
- X25519 key pairs and shared secrets (libcrypto through ctypes);
- HKDF-SHA256 from OpenSSL's own HKDF (the `openssl kdf` command): PRK and output with
  empty and non-empty salt and info, and HKDF-Expand alone with PRKs longer than 32
  bytes. Each value is also recomputed here from RFC 5869 with Python's hmac, and the
  two must agree;
- SHA-384 of messages around the padding boundaries (Python hashlib).

Build-time tool only (Stage 8 #13, D-094); the output is committed and `make check`
needs neither OpenSSL nor this script.
"""

import ctypes
import ctypes.util
import hashlib
import hmac
import random
import subprocess
import sys

TEXT_LENGTHS = [0, 1, 15, 16, 17, 31, 32, 33, 63, 64, 65, 100]
AAD_LENGTHS = [0, 1, 13, 16, 20, 37]
EVP_CTRL_AEAD_GET_TAG = 0x10

lib = ctypes.CDLL(ctypes.util.find_library("crypto"))
for name in ("EVP_CIPHER_fetch", "EVP_CIPHER_CTX_new", "EVP_PKEY_new_raw_private_key_ex",
             "EVP_PKEY_new_raw_public_key_ex", "EVP_PKEY_CTX_new_from_pkey"):
    getattr(lib, name).restype = ctypes.c_void_p
lib.EVP_CIPHER_fetch.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_char_p]
lib.EVP_CIPHER_CTX_free.argtypes = [ctypes.c_void_p]
lib.EVP_EncryptInit_ex.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p,
                                   ctypes.c_char_p, ctypes.c_char_p]
lib.EVP_EncryptUpdate.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                  ctypes.POINTER(ctypes.c_int), ctypes.c_char_p,
                                  ctypes.c_int]
lib.EVP_EncryptFinal_ex.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                    ctypes.POINTER(ctypes.c_int)]
lib.EVP_CIPHER_CTX_ctrl.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int,
                                    ctypes.c_void_p]
lib.EVP_PKEY_new_raw_private_key_ex.argtypes = [ctypes.c_void_p, ctypes.c_char_p,
                                                ctypes.c_char_p, ctypes.c_char_p,
                                                ctypes.c_size_t]
lib.EVP_PKEY_new_raw_public_key_ex.argtypes = lib.EVP_PKEY_new_raw_private_key_ex.argtypes
lib.EVP_PKEY_get_raw_public_key.argtypes = [ctypes.c_void_p, ctypes.c_char_p,
                                            ctypes.POINTER(ctypes.c_size_t)]
lib.EVP_PKEY_CTX_new_from_pkey.argtypes = [ctypes.c_void_p, ctypes.c_void_p,
                                           ctypes.c_char_p]
lib.EVP_PKEY_derive_init.argtypes = [ctypes.c_void_p]
lib.EVP_PKEY_derive_set_peer.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
lib.EVP_PKEY_derive.argtypes = [ctypes.c_void_p, ctypes.c_char_p,
                                ctypes.POINTER(ctypes.c_size_t)]
lib.EVP_PKEY_free.argtypes = [ctypes.c_void_p]
lib.EVP_PKEY_CTX_free.argtypes = [ctypes.c_void_p]


def check(ok, what):
    if not ok:
        sys.exit("gen-tls-cases.py: OpenSSL call failed: " + what)


def aead_seal(algorithm, key, nonce, aad, plaintext):
    cipher = lib.EVP_CIPHER_fetch(None, algorithm, None)
    ctx = lib.EVP_CIPHER_CTX_new()
    check(cipher and ctx, "fetch " + algorithm.decode())
    check(lib.EVP_EncryptInit_ex(ctx, cipher, None, key, nonce) == 1, "init")
    out = ctypes.create_string_buffer(len(plaintext) + 16)
    n = ctypes.c_int(0)
    if aad:
        check(lib.EVP_EncryptUpdate(ctx, None, ctypes.byref(n), aad, len(aad)) == 1, "aad")
    total = 0
    if plaintext:
        check(lib.EVP_EncryptUpdate(ctx, out, ctypes.byref(n), plaintext,
                                    len(plaintext)) == 1, "update")
        total = n.value
    check(lib.EVP_EncryptFinal_ex(ctx, ctypes.byref(out, total), ctypes.byref(n)) == 1,
          "final")
    total += n.value
    tag = ctypes.create_string_buffer(16)
    check(lib.EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_AEAD_GET_TAG, 16, tag) == 1, "tag")
    lib.EVP_CIPHER_CTX_free(ctx)
    check(total == len(plaintext), "length")
    return out.raw[:total], tag.raw


def x25519_public(private):
    key = lib.EVP_PKEY_new_raw_private_key_ex(None, b"X25519", None, private, 32)
    check(key, "X25519 key")
    out = ctypes.create_string_buffer(32)
    length = ctypes.c_size_t(32)
    check(lib.EVP_PKEY_get_raw_public_key(key, out, ctypes.byref(length)) == 1, "public")
    lib.EVP_PKEY_free(key)
    return out.raw


def x25519_shared(private, peer_public):
    key = lib.EVP_PKEY_new_raw_private_key_ex(None, b"X25519", None, private, 32)
    peer = lib.EVP_PKEY_new_raw_public_key_ex(None, b"X25519", None, peer_public, 32)
    ctx = lib.EVP_PKEY_CTX_new_from_pkey(None, key, None)
    check(key and peer and ctx, "X25519 derive setup")
    check(lib.EVP_PKEY_derive_init(ctx) == 1, "derive init")
    check(lib.EVP_PKEY_derive_set_peer(ctx, peer) == 1, "derive peer")
    out = ctypes.create_string_buffer(32)
    length = ctypes.c_size_t(32)
    check(lib.EVP_PKEY_derive(ctx, out, ctypes.byref(length)) == 1, "derive")
    lib.EVP_PKEY_CTX_free(ctx)
    lib.EVP_PKEY_free(peer)
    lib.EVP_PKEY_free(key)
    return out.raw


def openssl_hkdf(mode, key, salt, info, length):
    """OpenSSL's HKDF-SHA256 (`openssl kdf`); an empty salt or info is left out."""
    command = ["openssl", "kdf", "-keylen", str(length), "-kdfopt", "digest:SHA256",
               "-kdfopt", "mode:" + mode, "-kdfopt", "hexkey:" + key.hex()]
    if salt:
        command += ["-kdfopt", "hexsalt:" + salt.hex()]
    if info:
        command += ["-kdfopt", "hexinfo:" + info.hex()]
    command.append("HKDF")
    result = subprocess.run(command, capture_output=True, text=True)
    check(result.returncode == 0, "openssl kdf " + mode + ": " + result.stderr.strip())
    out = bytes.fromhex(result.stdout.strip().replace(":", ""))
    check(len(out) == length, "openssl kdf length")
    return out


def hkdf_expand(prk, info, length):
    """RFC 5869 section 2.3 with Python's hmac, to check OpenSSL's values."""
    okm, block, counter = b"", b"", 1
    while len(okm) < length:
        block = hmac.new(prk, block + info + bytes([counter]), hashlib.sha256).digest()
        okm += block
        counter += 1
    return okm[:length]


def hkdf(salt, ikm, info, length):
    prk = openssl_hkdf("EXTRACT_ONLY", ikm, salt, b"", 32)
    okm = openssl_hkdf("EXTRACT_AND_EXPAND", ikm, salt, info, length)
    check(prk == hmac.new(salt if salt else bytes(32), ikm, hashlib.sha256).digest(),
          "HKDF-Extract differs from hmac")
    check(okm == hkdf_expand(prk, info, length), "HKDF differs from hmac")
    return prk, okm


def c_hex(data, indent):
    text = data.hex()
    if not text:
        return '""'
    parts = [text[i:i + 64] for i in range(0, len(text), 64)]
    return ("\n" + " " * indent).join('"%s"' % p for p in parts)


def main():
    rng = random.Random(8446)
    out = []
    out.append("/* Generated by tests/slopcrypto/gen/gen-tls-cases.py from OpenSSL "
               "(libcrypto and\n * `openssl kdf`) and Python hashlib; do not edit "
               "(Stage 8 #13, D-094). */\n")
    for algorithm, name, key_size in ((b"AES-128-GCM", "aes128_gcm", 16),
                                      (b"ChaCha20-Poly1305", "chacha20_poly1305", 32)):
        out.append("static const struct aead_case %s_cases[] = {" % name)
        for text_length in TEXT_LENGTHS:
            for aad_length in AAD_LENGTHS:
                key = rng.randbytes(key_size)
                nonce = rng.randbytes(12)
                aad = rng.randbytes(aad_length)
                plaintext = rng.randbytes(text_length)
                ciphertext, tag = aead_seal(algorithm, key, nonce, aad, plaintext)
                out.append("    {%s,\n     %s,\n     %s,\n     %s,\n     %s,\n     %s},"
                           % (c_hex(key, 5), c_hex(nonce, 5), c_hex(aad, 5),
                              c_hex(plaintext, 5), c_hex(ciphertext, 5), c_hex(tag, 5)))
        out.append("};\n")

    out.append("static const struct x25519_case x25519_cases[] = {")
    for _ in range(16):
        a = rng.randbytes(32)
        b = rng.randbytes(32)
        public_a = x25519_public(a)
        public_b = x25519_public(b)
        shared = x25519_shared(a, public_b)
        check(shared == x25519_shared(b, public_a), "X25519 agreement")
        out.append("    {%s,\n     %s,\n     %s,\n     %s},"
                   % (c_hex(a, 5), c_hex(b, 5), c_hex(public_a, 5), c_hex(shared, 5)))
    out.append("};\n")

    out.append("static const struct hkdf_case hkdf_cases[] = {")
    for salt_length, info_length, length in ((0, 0, 32), (0, 10, 1), (13, 0, 33),
                                             (32, 20, 64), (65, 3, 100), (5, 70, 65),
                                             (100, 100, 96), (1, 1, 31)):
        salt = rng.randbytes(salt_length)
        ikm = rng.randbytes(rng.randrange(1, 80))
        info = rng.randbytes(info_length)
        prk, okm = hkdf(salt, ikm, info, length)
        out.append("    {%s,\n     %s,\n     %s,\n     %s,\n     %s},"
                   % (c_hex(salt, 5), c_hex(ikm, 5), c_hex(info, 5), c_hex(prk, 5),
                      c_hex(okm, 5)))
    out.append("};\n")

    out.append("/* HKDF-Expand alone with PRKs longer than HashLen; HMAC hashes a key "
               "longer\n * than 64 bytes. */")
    out.append("static const struct hkdf_expand_case hkdf_expand_cases[] = {")
    for prk_length, info_length, length in ((33, 0, 32), (63, 5, 33), (64, 13, 64),
                                            (65, 1, 100), (100, 30, 65), (200, 0, 31)):
        prk = rng.randbytes(prk_length)
        info = rng.randbytes(info_length)
        okm = openssl_hkdf("EXPAND_ONLY", prk, b"", info, length)
        check(okm == hkdf_expand(prk, info, length), "HKDF-Expand differs from hmac")
        out.append("    {%s,\n     %s,\n     %s},"
                   % (c_hex(prk, 5), c_hex(info, 5), c_hex(okm, 5)))
    out.append("};\n")

    out.append("/* SHA-384 of the bytes (7 i + 3) mod 256, i = 0 .. length - 1. */")
    out.append("static const struct sha384_case sha384_cases[] = {")
    for length in (55, 56, 111, 112, 113, 127, 128, 129, 239, 240, 256):
        data = bytes((7 * i + 3) % 256 for i in range(length))
        out.append("    {%d, %s}," % (length, c_hex(hashlib.sha384(data).digest(), 9)))
    out.append("};")
    print("\n".join(out))


main()
