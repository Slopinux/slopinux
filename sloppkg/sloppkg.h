#ifndef SLOPPKG_H
#define SLOPPKG_H

/*
 * sloppkg: the Slopinux package manager (Stage 8, D-060, D-062). The file format,
 * limits and commands are specified in docs/SLOPPKG.md; every limit below is from there.
 *
 * Every path that comes from outside is opened with O_NONBLOCK (and checked with fstat
 * before use), so a FIFO or device planted in its place cannot make sloppkg wait forever.
 */

#include <stddef.h>

#include "slopcrypto.h"

#define SP_MAGIC "SLPKG01\n"
#define SP_MAGIC_SIZE 8
#define SP_HEADER_SIZE 108          /* magic, length, public key, signature */
#define SP_SIGNED_PREFIX 12         /* magic and length, signed with the manifest */
#define SP_MANIFEST_MAX (1024UL * 1024UL)
#define SP_NAME_MAX 64
#define SP_VERSION_MAX 64
#define SP_SUMMARY_MAX 200
#define SP_RELATIONS_MAX 256
#define SP_ENTRIES_MAX 65536UL
#define SP_PATH_MAX 1024
#define SP_COMPONENT_MAX 255
#define SP_FILE_SIZE_MAX (256UL * 1024UL * 1024UL)
#define SP_PAYLOAD_MAX (1024UL * 1024UL * 1024UL)
#define SP_ID_MAX 65535UL
#define SP_KEYS_MAX 64
#define SP_ERR_SIZE 256

/* ---- util.c --------------------------------------------------------------- */

/* A growable byte buffer; data is NUL-terminated after every append. */
struct sp_buf {
    char *data;
    size_t len;
    size_t cap;
};

int sp_buf_append(struct sp_buf *buf, const void *data, size_t len);
int sp_buf_appends(struct sp_buf *buf, const char *text);
int sp_buf_appendf(struct sp_buf *buf, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
void sp_buf_free(struct sp_buf *buf);

void sp_err(char *err, const char *format, ...) __attribute__((format(printf, 2, 3)));
void sp_hex(char *out, const unsigned char *bytes, size_t len); /* out: 2*len+1 */
int sp_unhex(unsigned char *out, const char *hex, size_t len);   /* exactly 2*len chars */
int sp_read_full(int fd, void *buf, size_t len);   /* 0, or -1 (errno; EIO on EOF) */
int sp_write_full(int fd, const void *buf, size_t len);
/* Read a whole regular file of at most `max` bytes (NUL-terminated). */
int sp_read_file(const char *path, size_t max, struct sp_buf *out, char *err);
/* Parse a decimal without leading zeros, at most `max`. */
int sp_parse_decimal(const char *text, size_t len, unsigned long max, unsigned long *out);

/* ---- version.c ------------------------------------------------------------ */

enum sp_op { SP_OP_NONE, SP_OP_EQ, SP_OP_LT, SP_OP_LE, SP_OP_GT, SP_OP_GE };

struct sp_relation {
    const char *text;           /* the whole value, for sorting and printing */
    char name[SP_NAME_MAX + 1];
    enum sp_op op;
    char version[SP_VERSION_MAX + 1];
};

int sp_name_valid(const char *name, size_t len);
int sp_version_valid(const char *version, size_t len);
int sp_version_compare(const char *a, const char *b);
int sp_relation_parse(const char *text, struct sp_relation *rel);
int sp_relation_satisfied(const struct sp_relation *rel, const char *version);

/* ---- manifest.c ------------------------------------------------------------ */

enum sp_entry_type { SP_ENTRY_DIR, SP_ENTRY_FILE, SP_ENTRY_CONFIG };

struct sp_entry {
    enum sp_entry_type type;
    unsigned int mode;
    unsigned long uid;
    unsigned long gid;
    unsigned long size;
    unsigned char sha256[SLOP_SHA256_DIGEST_SIZE];
    const char *path;
};

struct sp_manifest {
    char *raw;                  /* owned copy of the manifest bytes as signed */
    char *text;                 /* owned working copy; lines and fields split by NULs */
    size_t text_len;
    const char *name;
    const char *version;
    const char *arch;
    const char *summary;
    struct sp_relation *depends;
    size_t ndepends;
    struct sp_relation *conflicts;
    size_t nconflicts;
    struct sp_entry *entries;
    size_t nentries;
    unsigned long payload_size;
};

/* Why a path is refused, or NULL if it is a valid package path. */
const char *sp_path_problem(const char *path, size_t len);
int sp_manifest_parse(const char *data, size_t len, struct sp_manifest *m, char *err);
void sp_manifest_free(struct sp_manifest *m);
/* Index of the entry with this path, or -1. */
long sp_manifest_find(const struct sp_manifest *m, const char *path, size_t len);

/* ---- keys.c ------------------------------------------------------------------ */

struct sp_keyring {
    size_t count;
    unsigned char keys[SP_KEYS_MAX][SLOP_ED25519_PUBLIC_KEY_SIZE];
};

/* Load the trusted *.pub files from `dir`. A missing directory gives no keys. */
int sp_keyring_load(const char *dir, struct sp_keyring *ring, char *err);
int sp_keyring_has(const struct sp_keyring *ring, const unsigned char *key);
int sp_key_read(const char *path, unsigned char key[32], int secret, char *err);
int sp_keygen(const char *secret_path, const char *public_path, char *err);

/* ---- package.c --------------------------------------------------------------- */

struct sp_package {
    int fd;
    unsigned char signer[SLOP_ED25519_PUBLIC_KEY_SIZE];
    struct sp_manifest manifest;
    size_t next_entry;          /* payload is read strictly in entry order */
};

int sp_package_open(const char *path, const struct sp_keyring *ring,
                    struct sp_package *pkg, char *err);
/*
 * Read the payload of entry `index` (the next file or config entry in order), writing
 * it to `out` (or nowhere when out < 0) and checking its SHA-256. Returns 0 or -1.
 */
int sp_package_copy(struct sp_package *pkg, size_t index, int out, char *err);
/* Hash every remaining entry; returns 0 when all match. */
int sp_package_check_payload(struct sp_package *pkg, char *err);
void sp_package_close(struct sp_package *pkg);

/* ---- build.c ------------------------------------------------------------------- */

int sp_build(const char *secret_path, const char *out_path, const char *spec_path,
             const char *staging, char *err);

#endif
