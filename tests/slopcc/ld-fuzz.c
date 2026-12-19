/*
 * slopld-fuzz: generated inputs for slopld and sloparc (Stage 8 #14h, D-141,
 * docs/slopcc/README.md §12 "Tests"). Built with UBSan traps; runs ld_link() and
 * ar_build()/ar_parse() in-process.
 *
 *   slopld-fuzz COUNT -wWORKDIR SEED...
 *
 * SEEDs are real objects and archives of the build. First an interface check: ar_parse
 * must not read the byte after the size it is given (check_parse_bounds). Then COUNT
 * inputs are run, in turn:
 *
 *  - generated links (format-aware): one to five relocatable objects written here from
 *    the gABI layouts, with .text, .rodata (also mergeable and string sections), .data,
 *    .bss, .tdata, .tbss, .comment, the stack note and the property note; local, file and section
 *    symbols, global, weak, hidden, common (one in eight of size 0) and absolute ones
 *    (one section in eight empty, so labels also land in empty output sections), _start
 *    anywhere in the first object's .text, also at its end;
 *    undefined references between the objects (and some to nothing); relocations of
 *    the seven supported types (R_X86_64_GOTTPOFF on a mov or add) against every kind of symbol with small, large and
 *    boundary addends, and sometimes other types, symbol indexes and offsets out of
 *    range; some objects are put into an archive made by ar_build(); some links use
 *    --wrap. One in three is then damaged: fields of the ELF header, section headers,
 *    symbols or relocations set to boundary values, or bytes changed;
 *  - mutated seeds: a SEED with one to eight byte-level mutations (flips, boundary
 *    values at aligned offsets, ranges zeroed, duplicated or cut off), linked after a
 *    generated object that defines _start and refers to symbols the seed defines (for
 *    an archive, names from its index), so that members are pulled and relocated;
 *  - garbage: random bytes, some after the ELF or archive magic;
 *  - archives: generated (and damaged) objects through ar_build(); the result must be
 *    read back by ar_parse() with the same members and the expected index, and be the
 *    same bytes when built again.
 *
 * Every run has a memory limit of 64 MiB. A crash or UBSan trap kills the program and
 * a hang is caught by the caller's timeout. For every input the program checks:
 *
 *  - ld_link() succeeds exactly when no error was reported, and every diagnostic line
 *    is "slopld: error: ..." (sloparc's likewise);
 *  - an accepted output is a static executable as README §12 describes it: ELF header,
 *    3 to 5 program headers (LOAD R, LOAD RX, maybe LOAD RW, maybe TLS, GNU_STACK RW),
 *    the TLS segment at its alignment with its file bytes in LOAD RW, every LOAD
 *    segment page-aligned at file offset = address - 0x400000, its file bytes inside
 *    the file (a bss-only segment has none), below 0x80000000, none writable and
 *    executable, the entry point in the RX segment,
 *    every allocated section but .tbss inside a LOAD segment with its permissions, the symbol table
 *    well-formed;
 *  - the input took less than INPUT_BUDGET seconds; every 97th input gives the same
 *    bytes when linked again.
 *
 * The first MAX_SAVED accepted generated links are written to WORKDIR/accepted/N/
 * (inputs, output, map, wraps) for tests/slopcc/ld_fuzz_check.py, which checks every
 * relocation against the psABI model, the layout, readelf and the ELF audit.
 * The generator is deterministic (fixed seed).
 */

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include "arfile.h"
#include "elf.h"
#include "elfobj.h"
#include "ld.h"
#include "tool.h"

#define NAME "slopld-fuzz"
#define FUZZ_MEMORY ((size_t)64 << 20)
#define MAX_SEEDS 64
#define MAX_SEED_SIZE ((size_t)4 << 20)
#define MAX_OBJS 5
#define OBJ_CAP 65536
#define MAX_SECS 16
#define MAX_SYMS 96
#define MAX_RELAS 256
#define MAX_NAMES 512
#define MAX_PATH 4096
#define MAX_SAVED 400
#define INPUT_BUDGET 20

/* ----------------------------------------------------------------- utilities */

static uint64_t rng = 0x2545f4914f6cdd1dULL;
static int failures;
static char work[MAX_PATH];
static char diag_path[MAX_PATH];
static unsigned saved;
static unsigned long long stats_links, stats_accepted, stats_archives, stats_ar_ok;

static uint64_t next_rand(void)
{
    rng ^= rng << 13;
    rng ^= rng >> 7;
    rng ^= rng << 17;
    return rng;
}

/* A number in [0, n); 0 if n is 0. */
static size_t pick(size_t n)
{
    uint64_t r = next_rand();

    return n == 0 ? 0 : (size_t)(r % n);
}

static int one_in(unsigned n)
{
    return pick(n) == 0;
}

static void failf(const char *what, unsigned long long input)
{
    (void)fprintf(stderr, "%s: input %llu: %s\n", NAME, input, what);
    failures++;
}

static int write_file(const char *path, const unsigned char *data, size_t size)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    size_t done = 0;

    if (fd < 0)
        return -1;
    while (done < size) {
        ssize_t n = write(fd, data + done, size - done);

        if (n <= 0) {
            (void)close(fd);
            return -1;
        }
        done += (size_t)n;
    }
    return close(fd);
}

static int read_whole(const char *path, unsigned char **data, size_t *size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    struct stat st;
    unsigned char *p;
    size_t got = 0;

    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        (unsigned long long)st.st_size > MAX_SEED_SIZE) {
        (void)close(fd);
        return -1;
    }
    p = malloc((size_t)st.st_size + 1);
    if (p == NULL) {
        (void)close(fd);
        return -1;
    }
    while (got < (size_t)st.st_size) {
        ssize_t n = read(fd, p + got, (size_t)st.st_size - got);

        if (n <= 0) {
            free(p);
            (void)close(fd);
            return -1;
        }
        got += (size_t)n;
    }
    (void)close(fd);
    *data = p;
    *size = got;
    return 0;
}

/* ------------------------------------------------------- the object generator */

struct gsec {
    const char *name;
    uint32_t type;
    uint64_t flags, size, align, entsize;
    uint32_t link, info;
    unsigned char *data;    /* NULL for NOBITS */
};

struct gsym {
    char name[48];
    unsigned char bind, type, other;
    uint16_t shndx;
    uint64_t value, size;
};

struct grela {
    unsigned sec;           /* the section it applies to */
    uint64_t offset;
    uint32_t type, sym;
    int64_t addend;
};

struct gobj {
    struct gsec sec[MAX_SECS];
    unsigned nsec;          /* section 0 is the null section */
    struct gsym sym[MAX_SYMS];
    unsigned nsym, nlocal;
    struct grela rela[MAX_RELAS];
    unsigned nrela;
    unsigned char contents[MAX_SECS][1024];
    unsigned char out[OBJ_CAP];
    size_t len;
    /* Offsets in out, for damaging fields afterwards. */
    size_t shoff, symoff, relaoff[MAX_SECS];
};

static struct gobj objs[MAX_OBJS + 1];
/* Names other objects may refer to: defined by the generated objects of this link. */
static char names[MAX_NAMES][48];
static unsigned char name_tls[MAX_NAMES]; /* the name is thread-local */
static unsigned nnames;
/* A clean link is valid by construction (addends and absolute values in range, no bad
   type, index or offset, every reference defined); the others may be wrong anywhere. */
static int clean;

static const uint64_t interesting64[] = {
    0, 1, 2, 3, 4, 7, 8, 15, 16, 0x7f, 0x80, 0xff, 0x100, 0xfff, 0x1000, 0x7fff, 0x8000,
    0xffff, 0x10000, 0x7fffffff, 0x80000000, 0xffffffff, 0x100000000ULL,
    0x400000, 0x401000, 0x7fffffffffffffffULL, 0x8000000000000000ULL,
    0xfffffffffffffff0ULL, 0xffffffff80000000ULL, 0xffffffff7fffffffULL,
    0xffffffffffffffffULL
};
#define NINTERESTING (sizeof interesting64 / sizeof interesting64[0])

static uint64_t interesting(void)
{
    return interesting64[pick(NINTERESTING)];
}

static unsigned add_sec(struct gobj *g, const char *name, uint32_t type, uint64_t flags,
                        uint64_t size, uint64_t align)
{
    unsigned i = g->nsec++;
    struct gsec *s = &g->sec[i];
    size_t k;

    memset(s, 0, sizeof *s);
    s->name = name;
    s->type = type;
    s->flags = flags;
    s->size = size;
    s->align = align;
    if (type != SHT_NOBITS) {
        s->data = g->contents[i];
        for (k = 0; k < size && k < sizeof g->contents[i]; k++)
            s->data[k] = (unsigned char)next_rand();
    }
    return i;
}

static unsigned add_sym(struct gobj *g, const char *name, unsigned bind, unsigned type,
                        unsigned shndx, uint64_t value, uint64_t size)
{
    struct gsym *y;

    if (g->nsym == MAX_SYMS)
        return 0;
    y = &g->sym[g->nsym];
    memset(y, 0, sizeof *y);
    (void)snprintf(y->name, sizeof y->name, "%s", name);
    y->bind = (unsigned char)bind;
    y->type = (unsigned char)type;
    y->shndx = (uint16_t)shndx;
    y->value = value;
    y->size = size;
    return g->nsym++;
}

static void add_name(const char *name, int tls)
{
    if (nnames == MAX_NAMES)
        return;
    name_tls[nnames] = (unsigned char)tls;
    (void)snprintf(names[nnames++], sizeof names[0], "%s", name);
}

static uint64_t pow2_upto(unsigned max_shift)
{
    return (uint64_t)1 << pick(max_shift + 1);
}

/* Output sections an object may have, by kind. */
static const struct {
    const char *name;
    uint32_t type;
    uint64_t flags, entsize;
} sec_kinds[] = {
    { ".text.hot", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, 0 },
    { ".rodata", SHT_PROGBITS, SHF_ALLOC, 0 },
    { ".rodata.str1.1", SHT_PROGBITS, SHF_ALLOC | SHF_MERGE | SHF_STRINGS, 1 },
    { ".rodata.cst8", SHT_PROGBITS, SHF_ALLOC | SHF_MERGE, 8 },
    { ".data", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, 0 },
    { ".data.rel.local", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE, 0 },
    { ".bss", SHT_NOBITS, SHF_ALLOC | SHF_WRITE, 0 },
    { ".bss.x", SHT_NOBITS, SHF_ALLOC | SHF_WRITE, 0 },
    { ".tdata", SHT_PROGBITS, SHF_ALLOC | SHF_WRITE | SHF_TLS, 0 },
    { ".tbss", SHT_NOBITS, SHF_ALLOC | SHF_WRITE | SHF_TLS, 0 },
    { ".comment", SHT_PROGBITS, SHF_MERGE | SHF_STRINGS, 1 },
    { ".note.gnu.property", SHT_NOTE, SHF_ALLOC, 0 }
};
#define NKINDS (sizeof sec_kinds / sizeof sec_kinds[0])

/* 1 if section s of g is thread-local. */
static int tls_sec(const struct gobj *g, unsigned s)
{
    return (g->sec[s].flags & SHF_TLS) != 0;
}

/* Type for a symbol of section s: `other`, or STT_TLS for a thread-local section (the
   wrong one now and then, if the link may be wrong). */
static unsigned sym_type(const struct gobj *g, unsigned s, unsigned other)
{
    int tls = tls_sec(g, s);

    if (!clean && one_in(100))
        tls = !tls;
    return tls ? STT_TLS : other;
}

/* Builds object k of n: its sections, symbols and relocations (not yet the bytes). */
static void gen_object(struct gobj *g, unsigned k, int wrap)
{
    unsigned text, i, j, alloc[MAX_SECS], nalloc = 0;
    char buf[48];

    g->nsec = 0;
    g->nsym = 0;
    g->nrela = 0;
    (void)add_sec(g, "", SHT_NULL, 0, 0, 0);
    text = add_sec(g, ".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, 16 + pick(200),
                   pow2_upto(6));
    alloc[nalloc++] = text;
    for (i = 0; i < NKINDS && g->nsec < MAX_SECS - 6; i++) {
        unsigned s;
        uint64_t size;

        if (!one_in(3))
            continue;
        /* One in eight is empty, so that labels land in empty output sections. */
        if (one_in(8))
            size = 0;
        else
            size = sec_kinds[i].type == SHT_NOBITS ? pick(4096) : 8 + pick(300);
        if (sec_kinds[i].entsize == 8)
            size = (size + 7) & ~(uint64_t)7;
        s = add_sec(g, sec_kinds[i].name, sec_kinds[i].type, sec_kinds[i].flags, size,
                    sec_kinds[i].type == SHT_NOTE ? 8 : pow2_upto(one_in(20) ? 12 : 5));
        g->sec[s].entsize = sec_kinds[i].entsize;
        if (sec_kinds[i].entsize == 1 && size > 0 && g->sec[s].data != NULL)
            g->sec[s].data[size - 1] = 0;
        if ((sec_kinds[i].flags & SHF_ALLOC) != 0 && sec_kinds[i].type != SHT_NOTE)
            alloc[nalloc++] = s;
    }
    if (!one_in(4))
        (void)add_sec(g, ".note.GNU-stack", SHT_PROGBITS, 0, 0, 1);

    /* Locals: the null symbol, a file symbol, section symbols, labels. */
    (void)add_sym(g, "", 0, 0, 0, 0, 0);
    (void)snprintf(buf, sizeof buf, "gen%u.c", k);
    (void)add_sym(g, buf, STB_LOCAL, STT_FILE, SHN_ABS, 0, 0);
    for (i = 1; i < g->nsec; i++) {
        if (g->sec[i].type != SHT_NOTE || one_in(2))
            (void)add_sym(g, "", STB_LOCAL, STT_SECTION, i, 0, 0);
    }
    for (i = 0; i < 1 + pick(4); i++) {
        unsigned s = alloc[pick(nalloc)];

        (void)snprintf(buf, sizeof buf, ".L%u_%u", k, i);
        (void)add_sym(g, buf, STB_LOCAL, sym_type(g, s, i % 2 ? STT_NOTYPE : STT_OBJECT), s,
                      pick((size_t)g->sec[s].size + 1), pick(8));
    }
    if (one_in(8))
        (void)add_sym(g, "abs_local", STB_LOCAL, STT_NOTYPE, SHN_ABS,
                      clean ? pick(0x10000000) : interesting(), 0);
    g->nlocal = g->nsym;

    /* Globals. */
    if (k == 0) {
        /* Now and then the end of .text, which may be the end of the segment: refused. */
        size_t at = !clean && one_in(20) ? (size_t)g->sec[text].size
                                         : one_in(2) ? 0 : pick((size_t)g->sec[text].size);

        (void)add_sym(g, "_start", STB_GLOBAL, STT_FUNC, text, at, g->sec[text].size - at);
    }
    for (j = 0; j < 1 + pick(4); j++) {
        unsigned s = alloc[pick(nalloc)];
        unsigned y;

        (void)snprintf(buf, sizeof buf, "d%u_%u", k, j);
        y = add_sym(g, buf, one_in(6) ? STB_WEAK : STB_GLOBAL,
                    sym_type(g, s, g->sec[s].flags & SHF_EXECINSTR ? STT_FUNC : STT_OBJECT), s,
                    pick((size_t)g->sec[s].size + 1), pick(16));
        if (y != 0 && one_in(8))
            g->sym[y].other = one_in(2) ? STV_HIDDEN : STV_PROTECTED;
        add_name(buf, tls_sec(g, s));
    }
    for (j = 0; j < 4; j++) {
        unsigned s = alloc[pick(nalloc)];

        /* Every object's wN is an ordinary symbol, or they would not go together. */
        if (tls_sec(g, s))
            s = text;

        (void)snprintf(buf, sizeof buf, "w%u", j);
        switch (pick(6)) {
        case 0:
            (void)add_sym(g, buf, STB_WEAK, STT_OBJECT, s, pick((size_t)g->sec[s].size + 1), 4);
            break;
        case 1:
            (void)add_sym(g, buf, STB_GLOBAL, STT_OBJECT, SHN_COMMON, pow2_upto(6),
                          one_in(8) ? 0 : pick(300));
            break;
        case 2:
            if (!clean && one_in(4))
                (void)add_sym(g, buf, STB_GLOBAL, STT_OBJECT, s,
                              pick((size_t)g->sec[s].size + 1), 4);
            break;
        default:
            break;
        }
    }
    if (one_in(3)) {
        (void)snprintf(buf, sizeof buf, "a%u", k);
        (void)add_sym(g, buf, STB_GLOBAL, STT_NOTYPE, SHN_ABS,
                      !clean && one_in(2) ? interesting() : pick(0x10000000), 0);
        add_name(buf, 0);
    }
    if (wrap && k == 0) {
        (void)add_sym(g, "s1", STB_GLOBAL, STT_NOTYPE, 0, 0, 0);
        (void)add_sym(g, "__real_s1", STB_GLOBAL, STT_NOTYPE, 0, 0, 0);
    }
    if (wrap && k == 1) {
        (void)add_sym(g, "s1", STB_GLOBAL, STT_FUNC, text, 0, 1);
        (void)add_sym(g, "__wrap_s1", STB_GLOBAL, STT_FUNC, text, 1, 1);
    }
}

/* 1 if slopld keeps the section: allocated, and not the property note. */
static int kept(const struct gsec *s)
{
    return (s->flags & SHF_ALLOC) != 0 && s->type != SHT_NOTE;
}

/* The bytes before the field of a R_X86_64_GOTTPOFF: a mov or add of %rip-relative
   memory to a register; something else now and then, if the link may be wrong. */
static void put_instruction(unsigned char *p)
{
    p[0] = one_in(2) ? 0x48 : 0x4c;
    p[1] = one_in(2) ? 0x8b : 0x03;
    p[2] = (unsigned char)(0x05 | pick(8) << 3);
    if (!clean && one_in(20))
        p[pick(3)] = (unsigned char)next_rand();
}

/* References to names other objects define, and relocations; after every object's
   definitions are known. */
static void gen_refs(struct gobj *g)
{
    static unsigned char used[MAX_SECS][1024 / 64];
    unsigned i, n;
    size_t slot;

    for (i = 0; i < 1 + pick(6); i++) {
        size_t which = pick(nnames);
        int known = nnames > 0 && (clean || !one_in(12));
        int tls = known && name_tls[which] && (clean || !one_in(50));
        const char *nm = known ? names[which] : one_in(2) ? "w1" : "nowhere";
        unsigned j, dup = 0;

        for (j = g->nlocal; j < g->nsym; j++)
            dup |= strcmp(g->sym[j].name, nm) == 0;
        if (!dup)
            (void)add_sym(g, nm, !clean && one_in(10) ? STB_WEAK : STB_GLOBAL,
                          tls ? STT_TLS : STT_NOTYPE, 0, 0, 0);
    }
    memset(used, 0, sizeof used);
    n = pick(40);
    for (i = 0; i < n && g->nrela < MAX_RELAS; i++) {
        unsigned s = 1 + (unsigned)pick(g->nsec - 1);
        const struct gsec *sec = &g->sec[s];
        struct grela *r;
        unsigned width;
        int tls, tls_section;
        static const uint32_t types[] = { R_X86_64_64, R_X86_64_PC32, R_X86_64_PLT32,
                                          R_X86_64_32, R_X86_64_32S };

        if (sec->type != SHT_PROGBITS || (sec->flags & SHF_ALLOC) == 0 || sec->size < 8)
            continue;
        r = &g->rela[g->nrela++];
        r->sec = s;
        r->type = !clean && one_in(40) ? (uint32_t)pick(45) : types[pick(5)];
        if ((sec->flags & SHF_EXECINSTR) != 0 && r->type == R_X86_64_64 && !one_in(4))
            r->type = R_X86_64_PC32;
        r->sym = !clean && one_in(80) ? (uint32_t)(one_in(2) ? 0 : g->nsym + pick(3))
                                      : 1 + (uint32_t)pick(g->nsym - 1);
        /* A thread-local symbol takes a thread-local relocation; its section symbol none. */
        tls = r->sym < g->nsym && g->sym[r->sym].type == STT_TLS;
        tls_section = r->sym < g->nsym && g->sym[r->sym].type == STT_SECTION &&
                      tls_sec(g, g->sym[r->sym].shndx);
        if (tls_section && (clean || !one_in(20))) {
            g->nrela--;
            continue;
        }
        if (tls != (!clean && one_in(50)))
            r->type = one_in(2) ? R_X86_64_TPOFF32 : R_X86_64_GOTTPOFF;
        /* Only code has an instruction to rewrite. */
        if (r->type == R_X86_64_GOTTPOFF && (sec->flags & SHF_EXECINSTR) == 0 &&
            (clean || !one_in(20)))
            r->type = R_X86_64_TPOFF32;
        width = r->type == R_X86_64_64 ? 8 : 4;
        /* Fields do not overlap (the checker recomputes each one): one per 8-byte slot,
           at its start or, for a 4-byte field, maybe at its middle. */
        slot = pick(sec->size / 8);
        if (used[s][slot / 8] & (1u << (slot % 8))) {
            g->nrela--;
            continue;
        }
        used[s][slot / 8] |= (unsigned char)(1u << (slot % 8));
        r->offset = !clean && one_in(60) ? sec->size - width + 1 + pick(8)
                                         : slot * 8 + (width == 4 ? 4 * pick(2) : 0);
        if (r->type == R_X86_64_GOTTPOFF && r->offset <= sec->size) {
            r->offset = slot * 8 + 4;
            put_instruction(sec->data + slot * 8 + 1);
        }
        switch (pick(8)) {
        case 0:
            r->addend = clean && r->type != R_X86_64_64 ? (int64_t)pick(0x1000000)
                                                         : (int64_t)interesting();
            break;
        case 1:
            r->addend = -(int64_t)pick(0x100000);
            break;
        default:
            r->addend = (int64_t)pick(64) - 32;
            break;
        }
        if (r->type == R_X86_64_GOTTPOFF && (clean || !one_in(20)))
            r->addend = -4;
        /* An absolute symbol may be small: keep S + A unsigned for R_X86_64_32. */
        if (clean && r->type == R_X86_64_32 && r->addend < 0)
            r->addend = -r->addend;
        /* A relocation against a symbol of a dropped section fails the link: rare. */
        if (r->sym < g->nsym && g->sym[r->sym].shndx != 0 && g->sym[r->sym].shndx < g->nsec &&
            !kept(&g->sec[g->sym[r->sym].shndx]) && (clean || !one_in(20)))
            g->nrela--;
    }
}

static void put16(unsigned char *p, uint64_t v) { elf_wr16(p, (uint16_t)v); }
static void put32(unsigned char *p, uint64_t v) { elf_wr32(p, (uint32_t)v); }

/* Writes g's bytes: header, contents, relocation sections, symbols, strings, names,
   section headers. Returns 0 if it does not fit. */
static int emit(struct gobj *g)
{
    unsigned char *o = g->out;
    size_t pos = ELF_EHDR_SIZE, strsize = 1, shstr;
    unsigned i, nrsec = 0, rsec_of[MAX_SECS], symtab, strtab, shstrtab, total;
    uint32_t name_off[MAX_SYMS];
    size_t sec_off[MAX_SECS + MAX_SECS + 3];

    memset(o, 0, sizeof g->out);
    for (i = 1; i < g->nsec; i++) {
        uint64_t a = g->sec[i].align ? g->sec[i].align : 1;

        if (a > 4096)
            a = 4096; /* the file offset need not follow the alignment */
        pos = (pos + a - 1) & ~(size_t)(a - 1);
        sec_off[i] = pos;
        if (g->sec[i].type != SHT_NOBITS) {
            size_t n = g->sec[i].size;

            if (n > sizeof g->contents[i] || pos + n > OBJ_CAP)
                return 0;
            memcpy(o + pos, g->sec[i].data, n);
            pos += n;
        }
    }
    /* Relocation sections, one per section that has relocations. */
    for (i = 1; i < g->nsec; i++) {
        unsigned k, n = 0;

        rsec_of[i] = 0;
        for (k = 0; k < g->nrela; k++)
            n += g->rela[k].sec == i;
        if (n == 0)
            continue;
        pos = (pos + 7) & ~(size_t)7;
        rsec_of[i] = g->nsec + nrsec++;
        sec_off[rsec_of[i]] = pos;
        g->relaoff[i] = pos;
        for (k = 0; k < g->nrela; k++) {
            const struct grela *r = &g->rela[k];

            if (r->sec != i)
                continue;
            if (pos + ELF_RELA_SIZE > OBJ_CAP)
                return 0;
            elf_wr64(o + pos + RA_OFFSET, r->offset);
            elf_wr64(o + pos + RA_INFO, (uint64_t)r->sym << 32 | r->type);
            elf_wr64(o + pos + RA_ADDEND, (uint64_t)r->addend);
            pos += ELF_RELA_SIZE;
        }
    }
    symtab = g->nsec + nrsec;
    strtab = symtab + 1;
    shstrtab = symtab + 2;
    total = symtab + 3;
    pos = (pos + 7) & ~(size_t)7;
    sec_off[symtab] = pos;
    g->symoff = pos;
    for (i = 0; i < g->nsym; i++) {
        const struct gsym *y = &g->sym[i];
        unsigned char *p = o + pos + (size_t)i * ELF_SYM_SIZE;

        if (pos + (size_t)(i + 1) * ELF_SYM_SIZE > OBJ_CAP)
            return 0;
        name_off[i] = 0;
        if (y->name[0] != '\0') {
            name_off[i] = (uint32_t)strsize;
            strsize += strlen(y->name) + 1;
        }
        put32(p + ST_NAME, name_off[i]);
        p[ST_INFO] = (unsigned char)(y->bind << 4 | y->type);
        p[ST_OTHER] = y->other;
        put16(p + ST_SHNDX, y->shndx);
        elf_wr64(p + ST_VALUE, y->value);
        elf_wr64(p + ST_SIZE, y->size);
    }
    pos += (size_t)g->nsym * ELF_SYM_SIZE;
    sec_off[strtab] = pos;
    if (pos + strsize > OBJ_CAP)
        return 0;
    o[pos] = 0;
    for (i = 0; i < g->nsym; i++) {
        if (name_off[i] != 0)
            memcpy(o + pos + name_off[i], g->sym[i].name, strlen(g->sym[i].name) + 1);
    }
    pos += strsize;
    /* Section names: each written in full ("", names, ".rela" + names, tables). */
    shstr = pos;
    sec_off[shstrtab] = pos;
    o[pos++] = 0;
    {
        size_t noff[MAX_SECS + MAX_SECS + 3];
        static const char *const tabs[3] = { ".symtab", ".strtab", ".shstrtab" };

        noff[0] = 0;
        for (i = 1; i < total; i++) {
            char nm[64];

            if (i < g->nsec)
                (void)snprintf(nm, sizeof nm, "%s", g->sec[i].name);
            else if (i < symtab) {
                unsigned t;

                for (t = 1; t < g->nsec && rsec_of[t] != i; t++)
                    ;
                (void)snprintf(nm, sizeof nm, ".rela%s", g->sec[t].name);
            } else {
                (void)snprintf(nm, sizeof nm, "%s", tabs[i - symtab]);
            }
            if (pos + strlen(nm) + 1 > OBJ_CAP)
                return 0;
            noff[i] = pos - shstr;
            memcpy(o + pos, nm, strlen(nm) + 1);
            pos += strlen(nm) + 1;
        }
        pos = (pos + 7) & ~(size_t)7;
        g->shoff = pos;
        if (pos + (size_t)total * ELF_SHDR_SIZE > OBJ_CAP)
            return 0;
        for (i = 1; i < total; i++) {
            unsigned char *p = o + pos + (size_t)i * ELF_SHDR_SIZE;
            uint32_t type, link = 0, info = 0;
            uint64_t flags = 0, size, align = 1, entsize = 0;

            if (i < g->nsec) {
                type = g->sec[i].type;
                flags = g->sec[i].flags;
                size = g->sec[i].size;
                align = g->sec[i].align;
                entsize = g->sec[i].entsize;
            } else if (i < symtab) {
                unsigned t, n = 0, k;

                for (t = 1; t < g->nsec && rsec_of[t] != i; t++)
                    ;
                for (k = 0; k < g->nrela; k++)
                    n += g->rela[k].sec == t;
                type = SHT_RELA;
                flags = SHF_INFO_LINK;
                size = (uint64_t)n * ELF_RELA_SIZE;
                align = 8;
                entsize = ELF_RELA_SIZE;
                link = symtab;
                info = t;
            } else if (i == symtab) {
                type = SHT_SYMTAB;
                size = (uint64_t)g->nsym * ELF_SYM_SIZE;
                align = 8;
                entsize = ELF_SYM_SIZE;
                link = strtab;
                info = g->nlocal;
            } else {
                type = SHT_STRTAB;
                size = i == strtab ? strsize : (g->shoff - shstr);
            }
            put32(p + SH_NAME, noff[i]);
            put32(p + SH_TYPE, type);
            elf_wr64(p + SH_FLAGS, flags);
            elf_wr64(p + SH_OFFSET, sec_off[i]);
            elf_wr64(p + SH_SIZE, size);
            put32(p + SH_LINK, link);
            put32(p + SH_INFO, info);
            elf_wr64(p + SH_ADDRALIGN, align);
            elf_wr64(p + SH_ENTSIZE, entsize);
        }
    }
    memcpy(o, "\177ELF", 4);
    o[ELF_EI_CLASS] = ELFCLASS64;
    o[ELF_EI_DATA] = ELFDATA2LSB;
    o[ELF_EI_VERSION] = EV_CURRENT;
    put16(o + EH_TYPE, ET_REL);
    put16(o + EH_MACHINE, EM_X86_64);
    put32(o + EH_VERSION, EV_CURRENT);
    elf_wr64(o + EH_SHOFF, g->shoff);
    put16(o + EH_EHSIZE, ELF_EHDR_SIZE);
    put16(o + EH_SHENTSIZE, ELF_SHDR_SIZE);
    put16(o + EH_SHNUM, total);
    put16(o + EH_SHSTRNDX, shstrtab);
    g->len = g->shoff + (size_t)total * ELF_SHDR_SIZE;
    return 1;
}

/* Damages one field of a written object (format-aware) or a few bytes. */
static void damage(struct gobj *g)
{
    unsigned char *o = g->out;
    uint64_t v = one_in(3) ? interesting() : next_rand();
    unsigned shnum = elf_rd16(o + EH_SHNUM);
    size_t at;

    switch (pick(6)) {
    case 0: { /* an ELF header field */
        static const unsigned char offs[] = { 4, 5, 6, 7, 8, EH_TYPE, EH_MACHINE, EH_VERSION,
                                              EH_SHOFF, EH_FLAGS, EH_EHSIZE, EH_PHNUM,
                                              EH_SHENTSIZE, EH_SHNUM, EH_SHSTRNDX };
        at = offs[pick(sizeof offs)];
        if (at < 16)
            o[at] = (unsigned char)v;
        else if (at == EH_SHOFF)
            elf_wr64(o + at, v);
        else if (at == EH_VERSION || at == EH_FLAGS)
            put32(o + at, v);
        else
            put16(o + at, v % 4 == 0 ? v : pick(shnum + 2));
        break;
    }
    case 1: { /* a section header field */
        static const unsigned char offs[] = { SH_NAME, SH_TYPE, SH_FLAGS, SH_OFFSET, SH_SIZE,
                                              SH_LINK, SH_INFO, SH_ADDRALIGN, SH_ENTSIZE };
        unsigned f = offs[pick(sizeof offs)];

        at = g->shoff + pick(shnum) * ELF_SHDR_SIZE + f;
        if (f == SH_FLAGS || f == SH_OFFSET || f == SH_SIZE || f == SH_ADDRALIGN ||
            f == SH_ENTSIZE)
            elf_wr64(o + at, one_in(2) ? v : elf_rd64(o + at) + pick(3) - 1);
        else
            put32(o + at, one_in(2) ? v : pick(shnum + 2));
        break;
    }
    case 2: { /* a symbol field */
        static const unsigned char offs[] = { ST_NAME, ST_INFO, ST_OTHER, ST_SHNDX, ST_VALUE,
                                              ST_SIZE };
        unsigned f = offs[pick(sizeof offs)];

        if (g->nsym == 0)
            break;
        at = g->symoff + pick(g->nsym) * ELF_SYM_SIZE + f;
        if (f == ST_INFO || f == ST_OTHER)
            o[at] = (unsigned char)v;
        else if (f == ST_SHNDX)
            put16(o + at, one_in(2) ? v : pick(shnum + 2));
        else if (f == ST_NAME)
            put32(o + at, v);
        else
            elf_wr64(o + at, v);
        break;
    }
    case 3: { /* a relocation field */
        unsigned s;

        for (s = 1; s < g->nsec && g->relaoff[s] == 0; s++)
            ;
        if (s == g->nsec)
            break;
        at = g->relaoff[s] + ELF_RELA_SIZE * pick(1 + pick(3)) + 8 * pick(3);
        if (at + 8 <= g->len)
            elf_wr64(o + at, one_in(2) ? v : (uint64_t)pick(g->nsym + 3) << 32 | pick(44));
        break;
    }
    default: { /* bytes */
        unsigned n = 1 + (unsigned)pick(4), i;

        for (i = 0; i < n; i++)
            o[pick(g->len)] = (unsigned char)next_rand();
        break;
    }
    }
}

/* -------------------------------------------------- checking an accepted output */

static int check_image(const unsigned char *p, size_t len, const char **why)
{
    unsigned phnum, shnum, i, j, loads = 0, stack = 0;
    uint64_t entry, shoff, prev_end = 0;
    uint64_t rw_va = 0, rw_fs = 0; /* the writable LOAD segment */
    unsigned tls = 0;
    int entry_ok = 0;

    *why = "header";
    if (len < ELF_EHDR_SIZE || memcmp(p, "\177ELF", 4) != 0 || p[ELF_EI_CLASS] != ELFCLASS64 ||
        p[ELF_EI_DATA] != ELFDATA2LSB || elf_rd16(p + EH_TYPE) != ET_EXEC ||
        elf_rd16(p + EH_MACHINE) != EM_X86_64 || elf_rd64(p + EH_PHOFF) != ELF_EHDR_SIZE ||
        p[ELF_EI_OSABI] != 0)
        return 0;
    phnum = elf_rd16(p + EH_PHNUM);
    shnum = elf_rd16(p + EH_SHNUM);
    shoff = elf_rd64(p + EH_SHOFF);
    entry = elf_rd64(p + EH_ENTRY);
    *why = "program header count";
    if (phnum < 3 || phnum > 5 || ELF_EHDR_SIZE + (size_t)phnum * ELF_PHDR_SIZE > len)
        return 0;
    *why = "section headers";
    if (shoff > len || (uint64_t)shnum * ELF_SHDR_SIZE > len - shoff ||
        elf_rd16(p + EH_SHSTRNDX) >= shnum)
        return 0;
    for (i = 0; i < phnum; i++) {
        const unsigned char *h = p + ELF_EHDR_SIZE + (size_t)i * ELF_PHDR_SIZE;
        uint32_t type = elf_rd32(h + PH_TYPE), flags = elf_rd32(h + PH_FLAGS);
        uint64_t off = elf_rd64(h + PH_OFFSET), va = elf_rd64(h + PH_VADDR);
        uint64_t fs = elf_rd64(h + PH_FILESZ), ms = elf_rd64(h + PH_MEMSZ);

        if (type == PT_GNU_STACK) {
            *why = "PT_GNU_STACK";
            if (flags != (PF_R | PF_W) || stack++ != 0 || i != phnum - 1)
                return 0;
            continue;
        }
        if (type == PT_TLS) {
            uint64_t al = elf_rd64(h + PH_ALIGN);

            *why = "PT_TLS";
            if (flags != PF_R || tls++ != 0 || i != phnum - 2 || fs > ms || al == 0 ||
                (al & (al - 1)) != 0 || va % al != 0 || off != va - LD_BASE ||
                va > LD_ADDR_LIMIT || ms > LD_ADDR_LIMIT - va ||
                (fs != 0 && (va != rw_va || fs > rw_fs)))
                return 0;
            continue;
        }
        *why = "a program header that is not PT_LOAD, PT_TLS or PT_GNU_STACK";
        if (type != PT_LOAD)
            return 0;
        *why = "segment flags";
        if (flags != (loads == 0 ? PF_R : loads == 1 ? PF_R | PF_X : PF_R | PF_W))
            return 0;
        *why = "segment placement";
        /* A segment without file contents (only .bss) may start past the file's end. */
        if (va % LD_PAGE != 0 || va < LD_BASE || off != va - LD_BASE || fs > ms ||
            (fs != 0 && (off > len || fs > len - off)) || va > LD_ADDR_LIMIT ||
            ms > LD_ADDR_LIMIT - va || va < prev_end ||
            elf_rd64(h + PH_ALIGN) < LD_PAGE)
            return 0;
        prev_end = (va + ms + LD_PAGE - 1) & ~(uint64_t)(LD_PAGE - 1);
        if (flags == (PF_R | PF_X) && entry >= va && entry < va + ms)
            entry_ok = 1;
        if (loads == 2) {
            rw_va = va;
            rw_fs = fs;
        }
        loads++;
    }
    *why = "segments";
    if (stack != 1 || loads != phnum - 1 - tls)
        return 0;
    *why = "entry point";
    if (!entry_ok)
        return 0;
    for (i = 1; i < shnum; i++) {
        const unsigned char *s = p + shoff + (size_t)i * ELF_SHDR_SIZE;
        uint32_t type = elf_rd32(s + SH_TYPE);
        uint64_t flags = elf_rd64(s + SH_FLAGS), addr = elf_rd64(s + SH_ADDR);
        uint64_t size = elf_rd64(s + SH_SIZE), off = elf_rd64(s + SH_OFFSET);
        int inside = 0;

        *why = "section contents outside the file";
        if (type != SHT_NOBITS && (off > len || size > len - off))
            return 0;
        if ((flags & SHF_ALLOC) == 0 || size == 0)
            continue;
        for (j = 0; j + 1 < phnum; j++) {
            const unsigned char *h = p + ELF_EHDR_SIZE + (size_t)j * ELF_PHDR_SIZE;
            uint64_t va = elf_rd64(h + PH_VADDR), ms = elf_rd64(h + PH_MEMSZ);
            uint32_t pf = elf_rd32(h + PH_FLAGS);
            uint32_t want = PF_R | ((flags & SHF_WRITE) ? PF_W : 0) |
                            ((flags & SHF_EXECINSTR) ? PF_X : 0);

            /* .tbss takes no memory in the program: it is in PT_TLS only. */
            if ((flags & SHF_TLS) != 0 && type == SHT_NOBITS)
                want = PF_R;
            if ((want == PF_R && elf_rd32(h + PH_TYPE) == PT_TLS) !=
                ((flags & SHF_TLS) != 0 && type == SHT_NOBITS))
                continue;

            if (addr >= va && size <= va + ms - addr && addr <= va + ms && pf == want)
                inside = 1;
        }
        *why = "an allocated section outside a segment with its permissions";
        if (!inside)
            return 0;
        if (type == SHT_SYMTAB) {
            *why = "symbol table";
            if (size % ELF_SYM_SIZE != 0)
                return 0;
        }
    }
    for (i = 1; i < shnum; i++) {
        const unsigned char *s = p + shoff + (size_t)i * ELF_SHDR_SIZE;
        uint64_t size = elf_rd64(s + SH_SIZE), off = elf_rd64(s + SH_OFFSET), k;
        uint32_t link = elf_rd32(s + SH_LINK), info = elf_rd32(s + SH_INFO);
        const unsigned char *ss;
        uint64_t strsz;

        if (elf_rd32(s + SH_TYPE) != SHT_SYMTAB)
            continue;
        *why = "symbol table";
        if (size % ELF_SYM_SIZE != 0 || link == 0 || link >= shnum || info > size / ELF_SYM_SIZE)
            return 0;
        ss = p + shoff + (size_t)link * ELF_SHDR_SIZE;
        strsz = elf_rd64(ss + SH_SIZE);
        if (strsz == 0 || p[elf_rd64(ss + SH_OFFSET) + strsz - 1] != 0)
            return 0;
        for (k = 1; k < size / ELF_SYM_SIZE; k++) {
            const unsigned char *y = p + off + k * ELF_SYM_SIZE;
            unsigned shndx = elf_rd16(y + ST_SHNDX), bind = y[ST_INFO] >> 4;

            if (elf_rd32(y + ST_NAME) >= strsz || (shndx >= shnum && shndx != SHN_ABS) ||
                shndx == SHN_UNDEF || (k < info) != (bind == STB_LOCAL))
                return 0;
        }
    }
    return 1;
}

/* Every line of the diagnostics file starts with "TOOL: error: ", and there is one for
   each error; after a fatal stop (the memory or the error limit) some are only counted. */
static int check_diag(const char *tool, unsigned errors, int fatal)
{
    unsigned char *data;
    size_t size, i = 0, plen;
    char prefix[32];
    unsigned n = 0;
    int ok = 1;

    if (read_whole(diag_path, &data, &size) != 0)
        return 0;
    (void)snprintf(prefix, sizeof prefix, "%s: error: ", tool);
    plen = strlen(prefix);
    while (i < size) {
        const unsigned char *nl = memchr(data + i, '\n', size - i);
        size_t end = nl != NULL ? (size_t)(nl - data) : size;

        if (end - i < plen || memcmp(data + i, prefix, plen) != 0 || nl == NULL)
            ok = 0;
        n++;
        i = end + 1;
    }
    free(data);
    if (!fatal ? n != errors : n == 0 || n > errors + 1 || n > TOOL_MAX_ERRORS + 1)
        ok = 0;
    return ok;
}

/* ------------------------------------------------------------------ one link */

struct link_input {
    char path[MAX_PATH];
    const unsigned char *data;
    size_t size;
};

static struct link_input inputs[MAX_OBJS + 2];
static unsigned ninputs;
static const char *wraps[1] = { "s1" };

/* Runs one link; returns 1 if it was accepted. Checks the invariants; with `save`
   writes an accepted link to WORKDIR/accepted/N. */
static int do_link(unsigned long long input, int nwrap, int save)
{
    struct tool t;
    struct ld_input_file in[MAX_OBJS + 2];
    struct ld_options opt;
    struct buf image, map;
    FILE *diag = fopen(diag_path, "w");
    time_t start = time(NULL);
    unsigned i;
    int ok;
    const char *why;

    if (diag == NULL) {
        failf("cannot open the diagnostics file", input);
        return 0;
    }
    for (i = 0; i < ninputs; i++) {
        in[i].path = inputs[i].path;
        in[i].data = inputs[i].data;
        in[i].size = inputs[i].size;
    }
    opt.inputs = in;
    opt.ninputs = ninputs;
    opt.wrap = wraps;
    opt.nwrap = (size_t)nwrap;
    opt.want_map = 1;
    tool_init(&t, "slopld", diag, FUZZ_MEMORY);
    buf_init(&image, &t);
    buf_init(&map, &t);
    ok = ld_link(&t, &opt, &image, &map);
    (void)fclose(diag);
    stats_links++;
    if (ok != (t.errors == 0))
        failf("ld_link's result and the error count disagree", input);
    if (!check_diag("slopld", t.errors, t.fatal))
        failf("a diagnostic line without \"slopld: error: \"", input);
    if (time(NULL) - start > INPUT_BUDGET)
        failf("the link took too long", input);
    if (ok) {
        stats_accepted++;
        if (!check_image(image.data, image.len, &why)) {
            (void)fprintf(stderr, "%s: input %llu: accepted output is wrong: %s\n", NAME,
                          input, why);
            failures++;
        }
        if (map.len == 0 || map.data[map.len - 1] != '\n')
            failf("the map does not end in a new-line", input);
        if (input % 97 == 0) {
            struct tool t2;
            struct buf image2, map2;

            tool_init(&t2, "slopld", NULL, FUZZ_MEMORY);
            buf_init(&image2, &t2);
            buf_init(&map2, &t2);
            if (!ld_link(&t2, &opt, &image2, &map2) || image2.len != image.len ||
                memcmp(image2.data, image.data, image.len) != 0 || map2.len != map.len ||
                memcmp(map2.data, map.data, map.len) != 0)
                failf("a second link gives different bytes", input);
            tool_release(&t2);
        }
        if (save && saved < MAX_SAVED) {
            char p[MAX_PATH + 32];

            for (i = 0; i < ninputs; i++) {
                if (write_file(inputs[i].path, inputs[i].data, inputs[i].size) != 0)
                    failf("cannot save an input", input);
            }
            (void)snprintf(p, sizeof p, "%s/accepted/%u/out", work, saved);
            if (write_file(p, image.data, image.len) != 0)
                failf("cannot save an output", input);
            (void)snprintf(p, sizeof p, "%s/accepted/%u/out.map", work, saved);
            if (write_file(p, map.data, map.len) != 0)
                failf("cannot save a map", input);
            (void)snprintf(p, sizeof p, "%s/accepted/%u/wraps", work, saved);
            if (write_file(p, (const unsigned char *)(nwrap ? "s1\n" : ""), nwrap ? 3 : 0) != 0)
                failf("cannot save the wraps", input);
            saved++;
        }
    }
    tool_release(&t);
    return ok;
}

/* -------------------------------------------------------------- archive checks */

/*
 * ar_parse reads nothing past the size it is given. A slopld input always has a byte
 * after its end that is not part of it (tool_read_file reads one byte more), so this is
 * checked here, with that byte placed deliberately: an archive whose odd-sized member
 * lacks its padding byte, followed in memory by the new-line the padding would be.
 */
static void check_parse_bounds(void)
{
    unsigned char a[8 + AR_HDR_SIZE + 2];
    char hdr[AR_HDR_SIZE + 1];
    struct tool t;
    struct archive ar;
    int ok;

    memcpy(a, "!<arch>\n", 8);
    (void)snprintf(hdr, sizeof hdr, "%-16s%-12s%-6s%-6s%-8s%-10u`\n", "a.o/", "0", "0", "0",
                   "644", 1u);
    memcpy(a + 8, hdr, AR_HDR_SIZE);
    a[8 + AR_HDR_SIZE] = 'x';
    a[8 + AR_HDR_SIZE + 1] = '\n';
    tool_init(&t, "slopld", NULL, FUZZ_MEMORY);
    ok = ar_parse(&t, &ar, "x.a", a, 8 + AR_HDR_SIZE + 2);
    tool_release(&t);
    if (!ok)
        failf("ar_parse refuses a well-formed archive (bounds check)", 0);
    tool_init(&t, "slopld", NULL, FUZZ_MEMORY);
    ok = ar_parse(&t, &ar, "x.a", a, 8 + AR_HDR_SIZE + 1);
    tool_release(&t);
    if (ok)
        failf("ar_parse read the byte after the archive's end", 0);
}

/* ar_build on objs[0..n): if accepted, ar_parse must read it back with the same
   members and the defined global symbols as index, and a second build must agree. */
static void check_archive(unsigned long long input, const struct gobj *list, unsigned n,
                          struct buf *keep)
{
    struct tool t, t2, tr;
    struct ar_input in[MAX_OBJS];
    struct buf out, out2;
    struct archive a;
    FILE *diag = fopen(diag_path, "w");
    char member_names[MAX_OBJS][32];
    unsigned i;
    int ok;

    if (diag == NULL) {
        failf("cannot open the diagnostics file", input);
        return;
    }
    for (i = 0; i < n; i++) {
        (void)snprintf(member_names[i], sizeof member_names[i], "dir/m%u-%s.o", i,
                       i % 2 ? "with-a-long-name" : "s");
        in[i].path = member_names[i];
        in[i].data = list[i].out;
        in[i].size = list[i].len;
    }
    tool_init(&t, "sloparc", diag, FUZZ_MEMORY);
    buf_init(&out, &t);
    ok = ar_build(&t, in, n, &out);
    (void)fclose(diag);
    stats_archives++;
    if (ok != (t.errors == 0))
        failf("ar_build's result and the error count disagree", input);
    if (!check_diag("sloparc", t.errors, t.fatal))
        failf("a diagnostic line without \"sloparc: error: \"", input);
    if (ok) {
        size_t expect_syms = 0;

        stats_ar_ok++;
        tool_init(&tr, "slopld", NULL, FUZZ_MEMORY);
        if (!ar_parse(&tr, &a, "x.a", out.data, out.len) || !a.has_index ||
            a.nmember != n) {
            failf("an archive from ar_build is not read back", input);
        } else {
            for (i = 0; i < n; i++) {
                struct eobj e;
                size_t j;

                if (a.member[i].size != in[i].size ||
                    memcmp(a.member[i].data, in[i].data, in[i].size) != 0 ||
                    strcmp(a.member[i].name, strrchr(in[i].path, '/') + 1) != 0)
                    failf("an archive member differs", input);
                if (!eobj_parse(&tr, &e, "m", in[i].data, in[i].size)) {
                    failf("an archived object does not parse again", input);
                    continue;
                }
                for (j = e.first_global; j < e.nsym; j++) {
                    if (e.sym[j].shndx == SHN_UNDEF ||
                        (e.sym[j].bind != STB_GLOBAL && e.sym[j].bind != STB_WEAK))
                        continue;
                    if (expect_syms >= a.nsym ||
                        strcmp(a.sym[expect_syms].name, e.sym[j].name) != 0 ||
                        a.sym[expect_syms].member != i)
                        failf("an index entry differs", input);
                    expect_syms++;
                }
            }
            if (expect_syms != a.nsym)
                failf("the index has extra entries", input);
        }
        tool_release(&tr);
        tool_init(&t2, "sloparc", NULL, FUZZ_MEMORY);
        buf_init(&out2, &t2);
        if (!ar_build(&t2, in, n, &out2) || out2.len != out.len ||
            memcmp(out2.data, out.data, out.len) != 0)
            failf("a second ar_build gives different bytes", input);
        tool_release(&t2);
        if (keep != NULL)
            buf_put(keep, out.data, out.len);
    }
    tool_release(&t);
}

/* --------------------------------------------------------------- input kinds */

static void set_path(unsigned i, unsigned long long input, const char *name, int keep)
{
    if (keep)
        (void)snprintf(inputs[i].path, sizeof inputs[i].path, "%s/accepted/%u/%s", work,
                       saved, name);
    else
        (void)snprintf(inputs[i].path, sizeof inputs[i].path, "in%llu-%s", input, name);
}

static void generated(unsigned long long input)
{
    unsigned n = 1 + (unsigned)pick(MAX_OBJS), i, k;
    int wrap, damaged = one_in(4), use_ar = n > 1 && one_in(4);

    clean = !damaged && !one_in(3);
    wrap = one_in(6) && (!clean || n > 1);
    char dir[MAX_PATH + 32];
    struct tool art;
    struct buf arbuf;

    nnames = 0;
    for (k = 0; k < n; k++)
        gen_object(&objs[k], k, wrap);
    for (k = 0; k < n; k++)
        gen_refs(&objs[k]);
    for (k = 0; k < n; k++) {
        if (!emit(&objs[k])) {
            failf("the generator overflowed its buffer", input);
            return;
        }
    }
    if (damaged) {
        unsigned times = 1 + (unsigned)pick(3);

        for (i = 0; i < times; i++)
            damage(&objs[pick(n)]);
    }
    if (!damaged && saved < MAX_SAVED) {
        (void)snprintf(dir, sizeof dir, "%s/accepted/%u", work, saved);
        if (mkdir(dir, 0755) != 0)
            failf("cannot make a directory for a saved link", input);
    }
    ninputs = 0;
    tool_init(&art, "sloparc", NULL, FUZZ_MEMORY);
    buf_init(&arbuf, &art);
    if (use_ar) {
        /* Object 0 stays an object; the others go into an archive. */
        check_archive(input, objs + 1, n - 1, &arbuf);
        set_path(0, input, "o0.o", !damaged);
        inputs[0].data = objs[0].out;
        inputs[0].size = objs[0].len;
        ninputs = 1;
        if (arbuf.len > 0) {
            set_path(1, input, "lib.a", !damaged);
            inputs[1].data = arbuf.data;
            inputs[1].size = arbuf.len;
            ninputs = 2;
        }
    } else {
        for (k = 0; k < n; k++) {
            char nm[16];

            (void)snprintf(nm, sizeof nm, "o%u.o", k);
            set_path(k, input, nm, !damaged);
            inputs[k].data = objs[k].out;
            inputs[k].size = objs[k].len;
        }
        ninputs = n;
    }
    if (!do_link(input, wrap, !damaged) && !damaged && saved < MAX_SAVED) {
        (void)snprintf(dir, sizeof dir, "%s/accepted/%u", work, saved);
        (void)rmdir(dir);
    }
    if (!use_ar && one_in(3))
        check_archive(input, objs, n, NULL);
    tool_release(&art);
}

struct seed {
    const char *path;
    unsigned char *data;
    size_t size;
    int is_archive;
    char syms[32][48];      /* symbols it defines (index names or global definitions) */
    unsigned nsyms;
};

static struct seed seeds[MAX_SEEDS];
static unsigned nseeds;
static unsigned char mutated[MAX_SEED_SIZE + 4096];

static void mutate(unsigned char *p, size_t *len)
{
    unsigned n = 1 + (unsigned)pick(8), i;

    for (i = 0; i < n && *len > 0; i++) {
        size_t at = pick(*len);

        switch (pick(7)) {
        case 0:
            p[at] ^= (unsigned char)(1u << pick(8));
            break;
        case 1:
            p[at] = (unsigned char)next_rand();
            break;
        case 2:
            at &= ~(size_t)7;
            if (at + 8 <= *len)
                elf_wr64(p + at, interesting());
            break;
        case 3:
            at &= ~(size_t)3;
            if (at + 4 <= *len)
                elf_wr32(p + at, (uint32_t)interesting());
            break;
        case 4: { /* zero a range */
            size_t n2 = pick(64);

            memset(p + at, 0, n2 < *len - at ? n2 : *len - at);
            break;
        }
        case 5: /* cut off */
            *len = at;
            break;
        default: { /* duplicate a range over another place */
            size_t from = pick(*len), n2 = pick(256);

            if (n2 > *len - from)
                n2 = *len - from;
            if (n2 > *len - at)
                n2 = *len - at;
            memmove(p + at, p + from, n2);
            break;
        }
        }
    }
}

/* A generated object defining _start and referring to `count` names of the seed. */
static void caller_object(const struct seed *s)
{
    struct gobj *g = &objs[MAX_OBJS];
    unsigned i;

    g->nsec = 0;
    g->nsym = 0;
    g->nrela = 0;
    (void)add_sec(g, "", SHT_NULL, 0, 0, 0);
    (void)add_sec(g, ".text", SHT_PROGBITS, SHF_ALLOC | SHF_EXECINSTR, 64, 16);
    (void)add_sec(g, ".note.GNU-stack", SHT_PROGBITS, 0, 0, 1);
    (void)add_sym(g, "", 0, 0, 0, 0, 0);
    g->nlocal = 1;
    (void)add_sym(g, "_start", STB_GLOBAL, STT_FUNC, 1, 0, 64);
    for (i = 0; i < 1 + pick(3) && s->nsyms > 0; i++) {
        const char *nm = s->syms[pick(s->nsyms)];
        unsigned y, j, dup = 0;

        for (j = 1; j < g->nsym; j++)
            dup |= strcmp(g->sym[j].name, nm) == 0;
        if (dup)
            continue;
        y = add_sym(g, nm, STB_GLOBAL, STT_NOTYPE, 0, 0, 0);
        g->rela[g->nrela].sec = 1;
        g->rela[g->nrela].offset = 4 * i;
        g->rela[g->nrela].type = R_X86_64_PLT32;
        g->rela[g->nrela].sym = y;
        g->rela[g->nrela].addend = -4;
        g->nrela++;
    }
    (void)emit(g);
}

static void seeded(unsigned long long input)
{
    const struct seed *s = &seeds[pick(nseeds)];
    size_t len = s->size;

    memcpy(mutated, s->data, len);
    if (!one_in(8))
        mutate(mutated, &len);
    caller_object(s);
    ninputs = 2;
    (void)snprintf(inputs[0].path, sizeof inputs[0].path, "caller.o");
    inputs[0].data = objs[MAX_OBJS].out;
    inputs[0].size = objs[MAX_OBJS].len;
    (void)snprintf(inputs[1].path, sizeof inputs[1].path, "%s", s->path);
    inputs[1].data = mutated;
    inputs[1].size = len;
    (void)do_link(input, 0, 0);
    if (!s->is_archive && one_in(4)) {
        struct tool t;
        struct ar_input in;
        struct buf out;

        /* sloparc on the mutated object: must not crash; errors are diagnosed. */
        in.path = s->path;
        in.data = mutated;
        in.size = len;
        tool_init(&t, "sloparc", NULL, FUZZ_MEMORY);
        buf_init(&out, &t);
        if (ar_build(&t, &in, 1, &out) != (t.errors == 0))
            failf("ar_build's result and the error count disagree", input);
        tool_release(&t);
    }
}

static void garbage(unsigned long long input)
{
    size_t len = pick(4096), i;

    for (i = 0; i < len; i++)
        mutated[i] = (unsigned char)next_rand();
    if (len >= 8 && one_in(2))
        memcpy(mutated, one_in(2) ? "\177ELF\002\001\001\000" : "!<arch>\n", 8);
    ninputs = 1;
    (void)snprintf(inputs[0].path, sizeof inputs[0].path, "garbage");
    inputs[0].data = mutated;
    inputs[0].size = len;
    (void)do_link(input, 0, 0);
}

static int load_seed(const char *path)
{
    struct seed *s;
    struct tool t;

    if (nseeds == MAX_SEEDS)
        return -1;
    s = &seeds[nseeds];
    s->path = path;
    if (read_whole(path, &s->data, &s->size) != 0)
        return -1;
    tool_init(&t, "seed", NULL, (size_t)256 << 20);
    s->nsyms = 0;
    if (ar_is_archive(s->data, s->size)) {
        struct archive a;
        size_t i;

        s->is_archive = 1;
        if (!ar_parse(&t, &a, path, s->data, s->size))
            return -1;
        for (i = 0; i < a.nsym && s->nsyms < 32; i += 1 + pick(8))
            (void)snprintf(s->syms[s->nsyms++], sizeof s->syms[0], "%s", a.sym[i].name);
    } else {
        struct eobj e;
        size_t i;

        if (!eobj_parse(&t, &e, path, s->data, s->size))
            return -1;
        for (i = e.first_global; i < e.nsym && s->nsyms < 32; i++) {
            if (e.sym[i].shndx != SHN_UNDEF)
                (void)snprintf(s->syms[s->nsyms++], sizeof s->syms[0], "%s", e.sym[i].name);
        }
    }
    tool_release(&t);
    nseeds++;
    return 0;
}

int main(int argc, char **argv)
{
    unsigned long long count = 0, i;
    const char *p;
    char dir[MAX_PATH + 32];
    int a;

    if (argc < 3) {
        (void)fprintf(stderr, "usage: %s COUNT -wWORKDIR SEED...\n", NAME);
        return 2;
    }
    for (p = argv[1]; *p >= '0' && *p <= '9' && count <= 10000000; p++)
        count = count * 10 + (unsigned long long)(*p - '0');
    if (*p != '\0' || p == argv[1] || count < 1 || count > 10000000) {
        (void)fprintf(stderr, "%s: bad count %s\n", NAME, argv[1]);
        return 2;
    }
    for (a = 2; a < argc; a++) {
        if (strncmp(argv[a], "-w", 2) == 0 && argv[a][2] != '\0') {
            (void)snprintf(work, sizeof work, "%s", argv[a] + 2);
        } else if (load_seed(argv[a]) != 0) {
            (void)fprintf(stderr, "%s: cannot use seed %s\n", NAME, argv[a]);
            return 2;
        }
    }
    if (work[0] == '\0' || nseeds == 0) {
        (void)fprintf(stderr, "%s: need -wWORKDIR and at least one seed\n", NAME);
        return 2;
    }
    check_parse_bounds();
    (void)snprintf(diag_path, sizeof diag_path, "%s/diag.txt", work);
    (void)snprintf(dir, sizeof dir, "%s/accepted", work);
    if (mkdir(dir, 0755) != 0) {
        (void)fprintf(stderr, "%s: cannot make %s\n", NAME, dir);
        return 2;
    }
    for (i = 0; i < count; i++) {
        unsigned k = (unsigned)(i % 20);

        if (k < 9)
            generated(i);
        else if (k < 16)
            seeded(i);
        else if (k < 18)
            garbage(i);
        else {
            unsigned n = 1 + (unsigned)pick(MAX_OBJS), j;
            int d = one_in(2);

            nnames = 0;
            clean = 0;
            for (j = 0; j < n; j++)
                gen_object(&objs[j], j, 0);
            for (j = 0; j < n; j++)
                gen_refs(&objs[j]);
            for (j = 0; j < n; j++) {
                if (!emit(&objs[j]))
                    failf("the generator overflowed its buffer", i);
            }
            if (d)
                damage(&objs[pick(n)]);
            check_archive(i, objs, n, NULL);
        }
    }
    (void)printf("%s: %llu inputs: %llu links (%llu accepted, %u saved), %llu archives "
                 "(%llu accepted); %d failures\n", NAME, count, stats_links, stats_accepted,
                 saved, stats_archives, stats_ar_ok, failures);
    return failures == 0 ? 0 : 1;
}
