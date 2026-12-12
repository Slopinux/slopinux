#ifndef SLOPCC_ARFILE_H
#define SLOPCC_ARFILE_H

/*
 * The System V / GNU `ar` archive format (docs/slopcc/README.md §10): reading for
 * slopld (arread.c), writing for sloparc (arwrite.c).
 *
 * An archive is the magic "!<arch>\n" followed by members, each a 60-byte header (name
 * 16, date 12, uid 6, gid 6, mode 8, size 10, "`\n") and `size` bytes of data, padded
 * with "\n" to an even offset. Special members: "/" the symbol index (a 32-bit
 * big-endian count, that many 32-bit big-endian header offsets, then that many
 * NUL-terminated names), "//" the long-name table ("NAME/\n" entries); a member whose
 * name does not fit in 15 bytes is called "/OFFSET" with the offset of its entry in that
 * table, any other is "NAME/".
 */

#include <stddef.h>
#include <stdint.h>

#include "tool.h"

#define AR_MAGIC "!<arch>\n"
#define AR_MAGIC_SIZE 8u
#define AR_HDR_SIZE 60u

struct ar_member {
    const char *name;           /* NUL-terminated copy */
    const unsigned char *data;  /* inside the archive's bytes */
    size_t size;
    size_t hdr;                 /* offset of its header in the archive */
};

struct ar_symbol {
    const char *name;           /* inside the archive's bytes, NUL-terminated (checked) */
    size_t member;              /* index into members */
};

struct archive {
    const char *path;
    size_t nmember;
    struct ar_member *member;   /* ordinary members, in file order */
    int has_index;
    size_t nsym;
    struct ar_symbol *sym;      /* the symbol index, in its order */
};

int ar_is_archive(const unsigned char *data, size_t size);

/*
 * Parses an archive. Refused with a diagnostic naming the file: a thin archive, a
 * truncated header or member, a size field that is not a decimal number, a missing
 * "`\n" or padding byte, a member name of another format (BSD "#1/", "/SYM64/"), a long
 * name outside the long-name table or not ending in "/\n", a second symbol index or
 * long-name table, a symbol index that is not the first member, whose counts do not
 * fit its size, whose names run past its end or whose offsets name no ordinary member.
 */
int ar_parse(struct tool *t, struct archive *a, const char *path,
             const unsigned char *data, size_t size);

/* One input of sloparc. */
struct ar_input {
    const char *path;           /* as given; the member name is its last component */
    const unsigned char *data;
    size_t size;
};

/*
 * Builds an archive from objects, in their order: the symbol index (every global or
 * weak symbol that an object defines, common symbols included, in member order and in
 * each member's symbol-table order), the long-name table if a name needs it, then the
 * members. Every date, uid and gid is 0 and every mode 644, so the output depends only
 * on the inputs' names and bytes. Each input must be an ELF64 x86-64 relocatable
 * object (eobj_parse) whose global symbols are global or weak; member names must be
 * unique, non-empty and contain no "/" or newline. Returns 0 after a diagnostic.
 */
int ar_build(struct tool *t, const struct ar_input *in, size_t n, struct buf *out);

#endif
