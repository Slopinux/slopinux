#ifndef SLOPCC_LD_H
#define SLOPCC_LD_H

/*
 * slopld, the Slopinux static linker (sub-item 14h, D-141, docs/slopcc/README.md §12).
 * It links ELF64 x86-64 relocatable objects and System V archives into a static
 * ET_EXEC executable without PT_INTERP, PT_DYNAMIC or any dynamic section.
 *
 * ldlink.c   ld_link(): the whole link, from input bytes to the output and map bytes
 * ldinput.c  adding objects and archives: what slopld supports, archive extraction
 * ldsym.c    the global symbol table and symbol resolution, --wrap
 * ldlayout.c output sections, segments and addresses
 * ldreloc.c  applying relocations, with overflow checks
 * ldwrite.c  the output file: headers, contents, symbol table
 * ldmap.c    the link map (-Map), in the format the ELF audit reads
 * ldmain.c   the command line
 */

#include <stddef.h>
#include <stdint.h>

#include "arfile.h"
#include "elfobj.h"
#include "tool.h"

/* Limits (each a diagnostic; README §12, "Limits"). */
#define LD_MAX_INPUTS 4096u           /* files on the command line */
#define LD_MAX_WRAPS 256u             /* --wrap options */
#define LD_MAX_OBJECTS 65536u         /* objects linked, archive members included */
#define LD_BASE 0x400000u             /* address of the first segment */
#define LD_PAGE 0x1000u               /* page size: segment alignment */
#define LD_ADDR_LIMIT 0x80000000u     /* every address below 2 GiB (small code model) */

/* Output sections, in address order. */
enum { OUT_RODATA, OUT_TEXT, OUT_TDATA, OUT_TBSS, OUT_DATA, OUT_BSS, OUT_COUNT };

/* What slopld does with an input section. */
enum {
    SK_IGNORE,    /* no contents of its own: null, symbol, string and relocation tables */
    SK_DISCARD,   /* contents dropped (.comment, .note.gnu.property); listed in the map */
    SK_STACK,     /* the .note.GNU-stack marker */
    SK_ALLOC      /* goes into output section `out` */
};

struct ld_sec {
    unsigned char kind;
    unsigned char out;        /* OUT_* for SK_ALLOC */
    unsigned rela;            /* index of the SHT_RELA section applying to it, or 0 */
    uint64_t off;             /* offset in the output section (after layout) */
    uint64_t addr;            /* address (after layout) */
};

struct ld_sym;

struct ld_obj {
    struct eobj e;
    const char *file;         /* the input file as given */
    const char *member;       /* archive member name, or NULL */
    size_t file_index;        /* position of the file on the command line */
    struct ld_sec *sec;       /* [e.shnum] */
    struct ld_sym **gsym;     /* [e.nsym]: the global entry of each non-local symbol;
                                 NULL for an undefined _GLOBAL_OFFSET_TABLE_ */
};

/* State of a global symbol. */
enum { GS_UNDEF, GS_DEFINED, GS_COMMON };

struct ld_sym {
    const char *name;
    struct ld_sym *hnext;     /* hash chain */
    unsigned char state;
    unsigned char weak_def;   /* defined by a weak definition */
    unsigned char strong_ref; /* referenced by a non-weak undefined symbol */
    unsigned char hidden;     /* some reference or definition is hidden or internal */
    struct ld_obj *def;       /* defining object (also for common) */
    size_t def_index;         /* its symbol index there */
    struct ld_obj *ref;       /* first object that referred to it while undefined */
    uint64_t common_size, common_align;
    uint64_t common_off;      /* offset in .bss of a common symbol (after layout) */
    uint64_t addr;            /* address (after layout); for a thread-local symbol its
                                 place in the initial image, ld->tls_addr + offset */
    size_t order;             /* order of creation, for a deterministic output */
};

#define LD_HASH_SIZE 65536u

struct ld_input_file {
    const char *path;
    const unsigned char *data;
    size_t size;
};

struct ld_options {
    const struct ld_input_file *inputs;
    size_t ninputs;
    const char *const *wrap;  /* --wrap symbols */
    size_t nwrap;
    int want_map;
};

struct ld_outsec {
    const char *name;
    uint64_t addr, size, align;
    size_t nsec;              /* input sections placed here */
    unsigned shndx;           /* index in the output's section headers, 0 if empty */
};

struct ld {
    struct tool *t;
    const struct ld_options *opt;
    struct ld_obj **obj;      /* linked objects, in link order */
    size_t nobj, objcap;
    struct ld_sym *hash[LD_HASH_SIZE];
    struct ld_sym **syms;     /* every global symbol, in creation order */
    size_t nsyms, symcap;
    const char **wrap_name;   /* "__wrap_" + each --wrap symbol */
    struct ld_outsec out[OUT_COUNT];
    uint64_t common_off;      /* the common symbols' block: offset in .bss and size */
    uint64_t common_size;
    /* The PT_TLS segment, the initial image of the thread-local storage (.tdata, then
       .tbss), if an input has any; tp is where the thread pointer lies relative to that
       image: its end, rounded up to the segment's alignment (x86-64 TLS variant II;
       sloplibc/src/static-tls.c places the image the same way). */
    int has_tls;
    uint64_t tls_addr, tls_filesz, tls_memsz, tls_align, tp;
    uint64_t entry;
    uint64_t headers_size;    /* ELF header and program headers */
    unsigned nphdr;
    unsigned char undefs_grown; /* the last ld_add_symbols() object adds to GNU ld's
                                   undefs list (see ldsym.c) */
    /* Archive extraction record for the map: member, referring object, symbol. */
    struct ld_pull {
        struct ld_obj *member;
        struct ld_obj *by;
        const char *sym;
    } *pull;
    size_t npull, pullcap;
};

/* ldlink.c: links `opt`'s inputs. On success returns 1 with the executable in `image`
   and, if opt->want_map, the map text in `map`. */
int ld_link(struct tool *t, const struct ld_options *opt, struct buf *image, struct buf *map);

/* ldinput.c */
int ld_add_file(struct ld *ld, size_t file_index);
const char *ld_where(const struct ld_obj *o);

/*
 * ldscan.c: which index entries of an archive the archive rule examines, and in which
 * order (README §12, "Archives"). After ld_scan_init, ld_scan_next gives the next entry
 * to examine (0 when none is due any more, which ends the archive); for each the caller
 * calls ld_scan_keep (its name is not wanted now) or ld_scan_forget (the entry can never
 * link its member: the member is linked, now or before, or the name is common and the
 * member does not define it strongly), and after linking a member ld_scan_wanted for
 * each name of the member's global symbols that is wanted after it. A later pass starts
 * only if the caller calls ld_scan_rescan (GNU ld starts one only when the member added
 * an entry to its undefs list; ldinput.c and ldsym.c say when).
 */
struct ld_scan {
    const struct archive *a;
    uint32_t nsym;            /* index entries */
    uint32_t ngroup;          /* distinct names among them */
    uint32_t hmask;
    uint32_t *head;           /* [hmask + 1] hash chains of groups: 1 + group, or 0 */
    uint32_t *hnext;          /* [nsym] the same for the next group of a chain */
    uint32_t *start;          /* [ngroup + 1] group g's slots are start[g] .. start[g + 1] */
    uint32_t *ent;            /* [nsym] slot -> index entry; by name, index order within */
    uint32_t *live;           /* [nsym + 1] union-find: the first live slot at or after */
    uint32_t *cur;            /* [ngroup] the slot a due group is at */
    unsigned char *flag;      /* [ngroup] due in this pass, due in the next pass */
    uint32_t *heap;           /* [ngroup] groups due in this pass, by their entry */
    size_t nheap;
    uint32_t *next;           /* [ngroup] groups due from their start in the next pass */
    size_t nnext;
    uint32_t group;           /* the group of the entry ld_scan_next gave last */
    unsigned char rescan;     /* 1 when the next pass may start */
};

int ld_scan_init(struct tool *t, struct ld_scan *s, const struct archive *a);
int ld_scan_next(struct ld_scan *s, size_t *entry);
void ld_scan_keep(struct ld_scan *s);
void ld_scan_forget(struct ld_scan *s);
void ld_scan_wanted(struct ld_scan *s, const char *name, size_t entry);
void ld_scan_rescan(struct ld_scan *s);

/* ldsym.c */
struct ld_sym *ld_lookup(struct ld *ld, const char *name, int create);
int ld_add_symbols(struct ld *ld, struct ld_obj *o);
int ld_check_undefined(struct ld *ld);
/* Every symbol and its definition agree on being thread-local; a diagnostic if not. */
int ld_check_tls(struct ld *ld);
/* The name a reference from an object resolves to under --wrap. */
const char *ld_wrapped(struct ld *ld, const char *name);
/* Address of symbol `i` of object `o` after layout; 0 with a diagnostic if it has
   none (a symbol of a discarded section). */
int ld_symbol_value(struct ld *ld, struct ld_obj *o, size_t i, uint64_t *value);

/* ldlayout.c */
int ld_layout(struct ld *ld);

/* ldreloc.c */
int ld_relocate(struct ld *ld, unsigned char *image);

/* ldwrite.c */
int ld_write(struct ld *ld, struct buf *image);

/* ldmap.c */
void ld_write_map(struct ld *ld, struct buf *map);

#endif
