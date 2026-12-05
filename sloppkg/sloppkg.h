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
#define SP_COMPONENT_MAX 245         /* 255 minus ".slpkg-new" (temporary names) */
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

/* ---- tree.c: safe paths below the installation root ------------------------------ */

#include <sys/stat.h>

/*
 * Open the directory that holds `path` (a validated package path, relative to the
 * root directory `rootfd`), walking every component with O_NOFOLLOW | O_DIRECTORY.
 * Returns the directory fd and points *base at the last component, or -1 with errno
 * (ELOOP or ENOTDIR when a component is a symlink or not a directory).
 */
int sp_tree_parent(int rootfd, const char *path, const char **base);
/* lstat of a package path without following any symlink on the way. */
int sp_tree_lstat(int rootfd, const char *path, struct stat *st);
/* SHA-256 of a regular file at a package path; -1 if it is missing or not regular. */
int sp_tree_hash(int rootfd, const char *path, unsigned char out[32]);
/* Open (creating with mode 0755 when `create`) a fixed relative directory path. */
int sp_tree_open_dir(int dirfd, const char *relpath, int create, char *err);

/* ---- db.c: the package database (docs/SLOPPKG.md §7) ----------------------------- */

struct sp_installed {
    struct sp_manifest manifest;
};

struct sp_db {
    const char *root;           /* the --root path, for paths handed to open() */
    int rootfd;
    int dbfd;                   /* var/lib/slop/pkg, or -1 when it does not exist */
    int installedfd;
    int lockfd;
    struct sp_installed *pkgs;  /* sorted by name */
    size_t npkgs;
    char **created;             /* created-dirs, sorted */
    size_t ncreated;
};

#define SP_DB_READ 0
#define SP_DB_WRITE 1

/* Open the root and database; for SP_DB_WRITE create it, lock it and recover. */
int sp_db_open(const char *root, int mode, struct sp_db *db, char *err);
void sp_db_close(struct sp_db *db);
/* Re-read the installed packages and created-dirs, keeping the lock. */
int sp_db_reload(struct sp_db *db, char *err);
const struct sp_installed *sp_db_find(const struct sp_db *db, const char *name);
/* The package (other than `skip`) that lists `path`, as a file when files_only. */
const struct sp_installed *sp_db_owner(const struct sp_db *db, const char *path,
                                       const char *skip, int files_only);
int sp_db_created(const struct sp_db *db, const char *path);
/* 1 when a journal is pending. */
int sp_db_journal_pending(const struct sp_db *db);
/* Read a database file in `dirfd` with owner, mode and size checks (ENOENT: -1, no message). */
int sp_db_read_file(int dirfd, const char *name, size_t max, struct sp_buf *out, char *err);

/* ---- txn.c: journalled transactions ---------------------------------------------- */

enum sp_jop { SP_J_MKDIR, SP_J_PUT, SP_J_PUTNEW, SP_J_DELETE, SP_J_RMDIR, SP_J_DBPUT,
              SP_J_DBDELETE };

struct sp_jline {
    enum sp_jop op;
    char *arg;
    unsigned int mode;          /* SP_J_MKDIR: the directory mode */
    unsigned long uid, gid;     /* SP_J_MKDIR */
};

struct sp_txn {
    char kind[16];              /* install, upgrade or remove */
    char name[SP_NAME_MAX + 1];
    struct sp_jline *lines;
    size_t n, cap;
};

int sp_txn_add(struct sp_txn *t, enum sp_jop op, const char *arg);
void sp_txn_free(struct sp_txn *t);
int sp_txn_begin(struct sp_db *db, const struct sp_txn *t, char *err);
int sp_txn_commit(struct sp_db *db, char *err);
int sp_txn_finish(struct sp_db *db, const struct sp_txn *t, char *err);
int sp_txn_rollback(struct sp_db *db, const struct sp_txn *t, char *err);
/* Complete or roll back a pending journal; *what is set to a message or NULL. */
int sp_txn_recover(struct sp_db *db, const char **what, char *err);
/* Stage a database file (installed/NAME or created-dirs) as NAME.slpkg-new. */
int sp_db_stage(struct sp_db *db, int dirfd, const char *name, const void *data,
                size_t len, char *err);
int sp_db_stage_created(struct sp_db *db, char **paths, size_t n, char *err);
/* Test builds only (SLOPPKG_FAULT_INJECTION): exit when SLOPPKG_FAIL_AT is reached. */
void sp_fault_point(void);
int sp_fsync_dir(int dirfd);

/* ---- ops.c: install, upgrade, remove ------------------------------------------------ */

int sp_install(struct sp_db *db, const char *path, const struct sp_keyring *ring,
               int upgrade, char *err);
int sp_remove(struct sp_db *db, const char *name, char *err);

/* ---- repo.c: repository indexes and repos.conf (docs/SLOPPKG.md §8) ---------------- */

#define SP_INDEX_MAGIC "SLPIDX1\n"
#define SP_INDEX_MAX (8UL * 1024UL * 1024UL)
#define SP_INDEX_PACKAGES_MAX 65536UL
#define SP_PACKAGE_FILE_MAX (SP_PAYLOAD_MAX + SP_MANIFEST_MAX + SP_HEADER_SIZE)
#define SP_REPOS_MAX 32
#define SP_REPO_NAME_MAX 32
#define SP_URL_MAX 1024

struct sp_index_pkg {
    const char *name;
    const char *version;
    const char *filename;
    unsigned long size;
    unsigned char sha256[SLOP_SHA256_DIGEST_SIZE];
    struct sp_relation *depends;
    size_t ndepends;
    struct sp_relation *conflicts;
    size_t nconflicts;
    size_t repo;                /* index into the repository list */
};

struct sp_index {
    char *text;                 /* owned working copy, split by NULs */
    unsigned long serial;
    struct sp_index_pkg *pkgs;
    size_t npkgs;
    struct sp_relation *relations; /* storage for every package's relations */
};

struct sp_repo {
    char name[SP_REPO_NAME_MAX + 1];
    char url[SP_URL_MAX + 1];
    struct sp_index index;
    int loaded;
};

struct sp_repos {
    struct sp_repo repos[SP_REPOS_MAX];
    size_t count;
};

int sp_index_parse(const char *text, size_t len, struct sp_index *idx, char *err);
void sp_index_free(struct sp_index *idx);
/* Check the header, the trusted key and the signature of a signed index file image. */
int sp_index_verify(const unsigned char *data, size_t len, const struct sp_keyring *ring,
                    const char **text, size_t *text_len, char *err);
int sp_index_build(const char *secret_path, unsigned long serial, const char *out_path,
                   const char *dir, char *err);
int sp_repos_load(const char *conf_path, struct sp_repos *repos, char *err);
/* Load the stored index of every configured repository (missing ones stay unloaded). */
int sp_repos_load_indexes(struct sp_db *db, struct sp_repos *repos,
                          const struct sp_keyring *ring, char *err);
void sp_repos_free(struct sp_repos *repos);
int sp_update(struct sp_db *db, struct sp_repos *repos, const struct sp_keyring *ring,
              char *err);

/* ---- http.c: a bounded HTTP/1.1 client (docs/SLOPPKG.md §9, D-065) ------------------ */

/* Streaming response parser state; also driven directly by the fuzz harness. */
struct sp_http {
    int state;
    int status;
    int out;                    /* body destination, or -1 to discard */
    unsigned long max;          /* largest body accepted */
    unsigned long body;         /* body bytes so far */
    unsigned long left;         /* bytes left in a Content-Length body or a chunk */
    unsigned long trailer_bytes;
    size_t head_len;
    char head[16384];
    size_t line_len;
    char line[256];
    char *err;
};

void sp_http_init(struct sp_http *h, int out, unsigned long max, char *err);
int sp_http_feed(struct sp_http *h, const unsigned char *data, size_t n);
int sp_http_finish(struct sp_http *h);
long sp_http_get(const char *base_url, const char *name, int out, unsigned long max,
                 char *err);

/* ---- fetch.c: getting repository files --------------------------------------------- */

/* Copy BASE-URL/NAME into `out`, at most `max` bytes. Returns the size or -1. */
long sp_fetch(const char *base_url, const char *name, int out, unsigned long max,
              char *err);

/* ---- resolve.c: install and upgrade by name ------------------------------------------ */

int sp_install_names(struct sp_db *db, struct sp_repos *repos, const struct sp_keyring *ring,
                     char **names, size_t count, int upgrade, char *err);

#endif
