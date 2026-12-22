/*
 * slopcc: the Slopinux C compiler (Stage 8 #14, D-095, docs/slopcc/README.md).
 *
 * The preprocessor, the parser, semantic analysis and the code generator for integer
 * and pointer code (14d) exist so far:
 *
 *   slopcc -E [-P] [-I dir] [-D name[=value]] [-U name] [-o out] file.c|file.S
 *   slopcc --dump-tree [-I dir] [-D name[=value]] [-U name] [-o out] file.c
 *   slopcc -fsyntax-only [-I dir] [-D name[=value]] [-U name] file.c
 *   slopcc --dump-types [-I dir] [-D name[=value]] [-U name] [-o out] file.c
 *   slopcc -S [-I dir] [-D name[=value]] [-U name] [-o out.s] file.c
 *   slopcc -c [-I dir] [-D name[=value]] [-U name] [-o out.o] file.c
 *   slopcc --dump-ir [-I dir] [-D name[=value]] [-U name] [-o out] file.c
 *
 * with -S, -c and --dump-ir also (14k, docs/slopcc/README.md §16):
 *   -fsanitize=undefined,float-cast-overflow -fsanitize-trap=all
 * and (14l, docs/slopcc/README.md §18):
 *   -O0 | -O1 | -O    [--opt-passes=fold,dce,regalloc]
 *
 * -E   preprocess
 * --dump-tree  preprocess and parse, and write the syntax tree as text (dump.c)
 * -fsyntax-only  preprocess, parse and analyse (types, constraints); no output
 * --dump-types  the same, and write the analysed tree as text (tdump.c)
 * -S   compile to x86-64 assembly text (AT&T syntax); without -o the output is the
 *      input's base name with .s, in the current directory (as other C compilers do)
 * -c   compile and assemble: the object file slopas makes of the -S output, with the
 *      slopas of slopcc's own directory (driver.c); without -o the input's base name
 *      with .o, in the current directory
 * --dump-ir  compile and write the code generator's IR as text (irdump.c)
 *      (one of the seven is required; slopcc does not link: slopld does)
 * -P   no #line markers in the output (-E only)
 * -I   add a directory to the #include search path (in order; no default directories)
 * -D   #define name value (value 1 without '='); name may be name(params)
 * -U   #undef name
 * -o   write the output to a file instead of standard output
 * -fsanitize=LIST  trap on undefined behaviour: LIST is `undefined` (the checks of
 *      GCC's -fsanitize=undefined that slopcc implements), `float-cast-overflow`, or
 *      both separated by a comma; it requires -fsanitize-trap=all, since slopcc has no
 *      sanitizer runtime library. Every other sanitizer option is refused.
 * -O1, -O  optimise (14l): constant folding and propagation, dead-code elimination and
 *      register allocation; -O0 (the default) turns it off; the last of them counts.
 *      Other levels (-O2, -O3, -Os, -Og, -Ofast, ...) are refused.
 * --opt-passes=LIST  with -O1, run only the listed transformations (comma-separated:
 *      fold, dce, regalloc), to show and test each on its own.
 *
 * A file whose name ends in ".S" is assembly source (D-214): __ASSEMBLER__ is
 * predefined and '$' may stand directly before a name or number (lex.c), also in the
 * files it includes.
 *
 * -D and -U act in command-line order after the predefined macros. Exit status: 0
 * success, 1 errors in the input or a slopas that is missing or fails (diagnostics on
 * standard error, no output written), 2 usage errors.
 */

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "cc.h"
#include "driver.h"

#define USAGE "usage: slopcc -E [-P] [-I dir] [-D name[=value]] [-U name] [-o out] file.c|file.S\n" \
              "       slopcc --dump-tree [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n" \
              "       slopcc -fsyntax-only [-I dir] [-D name[=value]] [-U name] file.c\n" \
              "       slopcc --dump-types [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n" \
              "       slopcc -S [-I dir] [-D name[=value]] [-U name] [-o out.s] file.c\n" \
              "       slopcc -c [-I dir] [-D name[=value]] [-U name] [-o out.o] file.c\n" \
              "       slopcc --dump-ir [-I dir] [-D name[=value]] [-U name] [-o out] file.c\n" \
              "       -fsanitize=undefined,float-cast-overflow -fsanitize-trap=all: " \
              "-S, -c and --dump-ir add the checks\n" \
              "       -O1 (or -O): -S, -c and --dump-ir optimise; -O0 (the default) does not; " \
              "--opt-passes=fold,dce,regalloc selects the transformations of -O1\n"

enum { MODE_NONE, MODE_PREPROCESS, MODE_DUMP_TREE, MODE_SYNTAX, MODE_DUMP_TYPES, MODE_ASM,
       MODE_OBJECT, MODE_DUMP_IR };

static const char *mode_option(int mode)
{
    switch (mode) {
    case MODE_PREPROCESS: return "-E";
    case MODE_DUMP_TREE: return "--dump-tree";
    case MODE_SYNTAX: return "-fsyntax-only";
    case MODE_ASM: return "-S";
    case MODE_OBJECT: return "-c";
    case MODE_DUMP_IR: return "--dump-ir";
    default: return "--dump-types";
    }
}

static int usage(const char *why, const char *what)
{
    if (what != NULL)
        (void)fprintf(stderr, "slopcc: %s: %s\n", why, what);
    else
        (void)fprintf(stderr, "slopcc: %s\n", why);
    (void)fputs(USAGE, stderr);
    return 2;
}

static int is_ident_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int is_ident_char(char c)
{
    return is_ident_start(c) || (c >= '0' && c <= '9');
}

/* Length of the identifier at the start of s (0 if none). */
static size_t ident_len(const char *s)
{
    size_t n = 0;

    if (!is_ident_start(s[0]))
        return 0;
    while (is_ident_char(s[n]))
        n++;
    return n;
}

static int write_all(int fd, const char *data, size_t len);

/*
 * The output: standard output, or the file `path`, opened only when the first byte is
 * written, so that an error found before (every refusal and error of the input) never
 * creates, truncates or removes anything. After a failed write the output is cleaned
 * up only where that cannot hurt: a regular file this run created is removed, an
 * existing regular file it truncated is left empty, anything else (a device, a pipe,
 * a terminal) keeps what was written (D-140 item 1).
 */
struct sink {
    const char *path;      /* NULL: standard output */
    int fd;                /* -1 until opened */
    int created;           /* this run created the file */
    int failed;            /* errno of a failed write */
};

static int sink_open(struct sink *k)
{
    int flags = O_WRONLY | O_CLOEXEC | O_NOCTTY;

    if (k->fd >= 0)
        return 0;
    if (k->path == NULL) {
        k->fd = 1;
        return 0;
    }
    k->fd = open(k->path, flags | O_CREAT | O_EXCL, 0644);
    if (k->fd >= 0) {
        k->created = 1;
        return 0;
    }
    if (errno == EEXIST) {
        /* an existing file, or a symbolic link (to a missing target too) */
        k->fd = open(k->path, flags | O_TRUNC);
        if (k->fd < 0 && errno == ENOENT)
            k->fd = open(k->path, flags | O_CREAT | O_TRUNC, 0644);
    }
    if (k->fd < 0) {
        (void)fprintf(stderr, "slopcc: cannot create %s: %s\n", k->path, strerror(errno));
        return -1;
    }
    return 0;
}

static int sink_write(void *ctx, const char *data, size_t len)
{
    struct sink *k = ctx;

    if (sink_open(k) < 0)
        return -1;
    if (write_all(k->fd, data, len) < 0) {
        k->failed = errno != 0 ? errno : EIO;
        (void)fprintf(stderr, "slopcc: cannot write %s: %s\n",
                      k->path != NULL ? k->path : "standard output", strerror(k->failed));
        return -1;
    }
    return 0;
}

/* Finishes the output: 0, or 1 when `ok` is 0 or the file cannot be closed (cleaned up
 * as said above). A successful run that wrote nothing still creates or truncates the
 * file. */
static int sink_close(struct sink *k, int ok)
{
    struct stat st, at;
    int fd, regular;

    if (ok && sink_open(k) < 0)
        return 1;
    if (k->path == NULL || k->fd < 0)
        return ok ? 0 : 1;
    fd = k->fd;
    k->fd = -1;
    regular = fstat(fd, &st) == 0 && S_ISREG(st.st_mode);
    if (ok) {
        if (close(fd) == 0)
            return 0;
        (void)fprintf(stderr, "slopcc: cannot write %s: %s\n", k->path, strerror(errno));
    } else {
        if (regular && !k->created)
            (void)ftruncate(fd, 0);
        (void)close(fd);
    }
    /* O_EXCL created `path` itself (it follows no link): removed only while the name
     * still is that regular file */
    if (regular && k->created && lstat(k->path, &at) == 0 && S_ISREG(at.st_mode) &&
        at.st_dev == st.st_dev && at.st_ino == st.st_ino)
        (void)unlink(k->path);
    return 1;
}

/* Analysis succeeded: writes the --dump-types text, or compiles (-S, --dump-ir), to
 * standard output or `output`. */
static int write_result(struct sema *sema, struct cc_buf *out, const char *output, int mode,
                        unsigned sanitize, unsigned opt)
{
    struct sink k;
    int rc;

    k.path = output;
    k.fd = -1;
    k.created = 0;
    k.failed = 0;
    if (mode == MODE_DUMP_TYPES)
        rc = cc_dump_types(sema, out, sink_write, &k);
    else
        rc = cc_codegen(sema, mode == MODE_DUMP_IR, sanitize, opt, out, sink_write, &k);
    return sink_close(&k, rc == 0 && !sema_errors(sema));
}

/* -c: the assembly goes into a file in memory, slopas makes the object in a second one,
 * and only then is `output` opened and written, so nothing that fails before touches it. */
static int write_object(struct sema *sema, struct cc_buf *out, const char *input,
                        const char *output, unsigned sanitize, unsigned opt)
{
    static char block[65536];
    struct sink text = { "the assembly in memory", -1, 0, 0 };
    struct sink k = { output, -1, 0, 0 };
    int obj, ok;

    text.fd = driver_memory_file();
    if (text.fd < 0)
        return 1;
    if (cc_codegen(sema, 0, sanitize, opt, out, sink_write, &text) != 0 || sema_errors(sema)) {
        (void)close(text.fd);
        return 1;
    }
    obj = driver_memory_file();
    if (obj < 0 || driver_assemble(input, text.fd, obj) < 0) {
        (void)close(text.fd);
        if (obj >= 0)
            (void)close(obj);
        return 1;
    }
    (void)close(text.fd);
    for (ok = 1; ok;) {
        ssize_t n = read(obj, block, sizeof block);

        if (n == 0)
            break;
        if (n > 0) {
            ok = sink_write(&k, block, (size_t)n) == 0;
        } else if (errno != EINTR) {
            (void)fprintf(stderr, "slopcc: cannot read the object in memory: %s\n",
                          strerror(errno));
            ok = 0;
        }
    }
    (void)close(obj);
    return sink_close(&k, ok);
}

/* Whether writing `output` would overwrite `input`: the same name, or another name of
 * the same existing file (`-S /dir/x.s` run in /dir, `-o ./x.c x.c`). */
static int same_file(const char *output, const char *input)
{
    struct stat so, si;

    if (strcmp(output, input) == 0)
        return 1;
    return stat(output, &so) == 0 && stat(input, &si) == 0 && so.st_dev == si.st_dev &&
           so.st_ino == si.st_ino;
}

/* The -S or -c output without -o: the input's base name with its suffix replaced by
 * `suffix`, .s or .o (or that appended), in the current directory (same_file() refuses
 * it if that is the input itself); NULL only when out of memory. */
static const char *output_name(struct pp *pp, const char *input, const char *suffix)
{
    const char *base = strrchr(input, '/'), *dot;
    size_t n;
    char *name;

    base = base != NULL ? base + 1 : input;
    dot = strrchr(base, '.');
    n = dot != NULL && dot != base ? (size_t)(dot - base) : strlen(base);
    name = pp_alloc(pp, n + 3);
    if (name == NULL)
        return NULL;
    memcpy(name, base, n);
    memcpy(name + n, suffix, 3);
    return name;
}

/* Whether the name ends in ".s", preprocessed assembly. */
static int is_asm_text(const char *name)
{
    size_t n = strlen(name);

    return n >= 2 && strcmp(name + n - 2, ".s") == 0;
}

static int write_all(int fd, const char *data, size_t len)
{
    while (len != 0) {
        ssize_t n = write(fd, data, len);

        if (n < 0) {
            if (errno == EINTR)
                continue;
            return -1;
        }
        data += n;
        len -= (size_t)n;
    }
    return 0;
}

/* Appends "#define NAME VALUE\n" or "#undef NAME\n" for one -D/-U option. Each option
 * is one line of <command line>, read without phases 1-2 (pp_push_command_line), so a
 * value cannot continue into the next option: -DA=x\ defines A as x followed by a
 * stray backslash token, and trigraphs in values are not replaced (as with GCC). */
static int add_option_line(struct pp *pp, struct cc_buf *cmd, char opt, const char *arg)
{
    size_t n = ident_len(arg);
    const char *eq;

    if (n == 0)
        return usage(opt == 'D' ? "-D needs a macro name" : "-U needs a macro name", arg);
    if (strchr(arg, '\n') != NULL || strchr(arg, '\r') != NULL)
        return usage("new-line in a macro option", NULL);
    if (opt == 'U') {
        if (arg[n] != '\0')
            return usage("-U takes a single identifier", arg);
        if (buf_append(pp, cmd, "#undef ", 7) < 0 || buf_append(pp, cmd, arg, n) < 0 ||
            buf_putc(pp, cmd, '\n') < 0)
            return 1;
        return 0;
    }
    if (arg[n] != '\0' && arg[n] != '=' && arg[n] != '(')
        return usage("-D takes name, name=value or name(params)=value", arg);
    eq = strchr(arg, '=');
    if (buf_append(pp, cmd, "#define ", 8) < 0)
        return 1;
    if (eq == NULL) {
        if (buf_append(pp, cmd, arg, strlen(arg)) < 0 || buf_append(pp, cmd, " 1\n", 3) < 0)
            return 1;
    } else {
        if (buf_append(pp, cmd, arg, (size_t)(eq - arg)) < 0 ||
            buf_putc(pp, cmd, ' ') < 0 ||
            buf_append(pp, cmd, eq + 1, strlen(eq + 1)) < 0 || buf_putc(pp, cmd, '\n') < 0)
            return 1;
    }
    return 0;
}

/* The transformations --opt-passes= names (14l, README §18): a comma-separated list of
 * fold, dce and regalloc, each at most once; 0, or a usage error's status. */
static int opt_passes(const char *option, const char *list, unsigned *mask)
{
    static const char *const names[] = { "fold", "dce", "regalloc" };
    static const unsigned bits[] = { OPT_FOLD, OPT_DCE, OPT_REGALLOC };

    *mask = 0;
    for (;;) {
        size_t n = 0;
        unsigned k;

        while (list[n] != '\0' && list[n] != ',')
            n++;

        for (k = 0; k < 3; k++) {
            if (strlen(names[k]) == n && strncmp(list, names[k], n) == 0)
                break;
        }
        if (k == 3 || (*mask & bits[k]))
            return usage("--opt-passes takes a comma-separated list of fold, dce and "
                         "regalloc, each at most once", option);
        *mask |= bits[k];
        if (list[n] == '\0')
            return 0;
        list += n + 1;
    }
}

/* The sanitizers slopcc implements, as GCC names them (14k, README §16). */
#define SAN_REFUSED "slopcc implements only -fsanitize=undefined and " \
                    "-fsanitize=float-cast-overflow, with -fsanitize-trap=all " \
                    "(docs/slopcc/README.md §16)"

/* Adds the comma-separated sanitizer names of a -fsanitize= option to *mask; 0, or a
 * usage error for an empty or unknown name. */
static int sanitize_list(const char *option, const char *list, unsigned *mask)
{
    const char *p = list;

    for (;;) {
        const char *end = strchr(p, ',');
        size_t n = end != NULL ? (size_t)(end - p) : strlen(p);

        if (n == 9 && memcmp(p, "undefined", 9) == 0)
            *mask |= SAN_UNDEFINED;
        else if (n == 19 && memcmp(p, "float-cast-overflow", 19) == 0)
            *mask |= SAN_FLOAT_CAST;
        else
            return usage("sanitizer not supported: " SAN_REFUSED, option);
        if (end == NULL)
            return 0;
        p = end + 1;
    }
}

/* The value of option `opt` at argv[*i] (attached or the next argument). */
static const char *option_value(int argc, char **argv, int *i)
{
    if (argv[*i][2] != '\0')
        return argv[*i] + 2;
    if (*i + 1 >= argc)
        return NULL;
    (*i)++;
    return argv[*i];
}

static int run(struct pp *pp, int argc, char **argv)
{
    struct cc_buf cmd = { NULL, 0, 0 };
    struct cc_buf out = { NULL, 0, 0 };
    const char *input = NULL, *output = NULL;
    int mode = MODE_NONE, markers = 1, trap = 0, optimise = 0, passes_given = 0, i, rc;
    unsigned sanitize = 0, passes = OPT_ALL;
    struct parser parser;
    struct sema *sema;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];

        if (a[0] != '-' || a[1] == '\0') {
            if (a[0] == '-')
                return usage("reading standard input is not supported", NULL);
            if (input != NULL)
                return usage("more than one input file", a);
            input = a;
        } else if (strcmp(a, "-E") == 0 || strcmp(a, "--dump-tree") == 0 ||
                   strcmp(a, "-fsyntax-only") == 0 || strcmp(a, "--dump-types") == 0 ||
                   strcmp(a, "-S") == 0 || strcmp(a, "-c") == 0 ||
                   strcmp(a, "--dump-ir") == 0) {
            int m = a[1] == 'E' ? MODE_PREPROCESS : a[1] == 'f' ? MODE_SYNTAX
                  : a[1] == 'S' ? MODE_ASM : a[1] == 'c' ? MODE_OBJECT
                  : strcmp(a, "--dump-tree") == 0 ? MODE_DUMP_TREE
                  : strcmp(a, "--dump-ir") == 0 ? MODE_DUMP_IR : MODE_DUMP_TYPES;

            if (mode != MODE_NONE && mode != m) {
                char both[64];

                (void)snprintf(both, sizeof both, "%s and %s cannot be combined",
                               mode_option(mode), mode_option(m));
                return usage(both, NULL);
            }
            mode = m;
        } else if (strcmp(a, "-P") == 0) {
            markers = 0;
        } else if (a[1] == 'I' || a[1] == 'D' || a[1] == 'U' || a[1] == 'o') {
            const char *v = option_value(argc, argv, &i);

            if (v == NULL || v[0] == '\0')
                return usage("missing value for option", a);
            if (a[1] == 'I') {
                if (pp_add_include_dir(pp, v) < 0)
                    return 1;
            } else if (a[1] == 'o') {
                if (output != NULL)
                    return usage("more than one -o", v);
                output = v;
            } else {
                rc = add_option_line(pp, &cmd, a[1], v);
                if (rc != 0)
                    return rc;
            }
        } else if (strncmp(a, "-fsanitize=", 11) == 0) {
            rc = sanitize_list(a, a + 11, &sanitize);
            if (rc != 0)
                return rc;
        } else if (strcmp(a, "-O0") == 0 || strcmp(a, "-O1") == 0 || strcmp(a, "-O") == 0) {
            optimise = a[2] != '0';
        } else if (strncmp(a, "-O", 2) == 0) {
            return usage("optimisation level not supported: slopcc has -O0 (the default) "
                         "and -O1 (or -O; docs/slopcc/README.md §18)", a);
        } else if (strncmp(a, "--opt-passes=", 13) == 0) {
            rc = opt_passes(a, a + 13, &passes);
            if (rc != 0)
                return rc;
            passes_given = 1;
        } else if (strcmp(a, "-fsanitize-trap=all") == 0) {
            trap = 1;
        } else if (strncmp(a, "-fsanitize", 10) == 0 || strncmp(a, "-fno-sanitize", 13) == 0) {
            return usage("sanitizer option not supported: " SAN_REFUSED, a);
        } else {
            return usage("unknown option", a);
        }
    }
    if (mode == MODE_NONE)
        return usage("one of -E (preprocess), --dump-tree (parse), -fsyntax-only, "
                     "--dump-types (analyse), -S (compile to assembly), -c (compile to "
                     "an object) and --dump-ir is required; slopcc does not link: run "
                     "slopld (docs/slopcc/README.md)", NULL);
    if (mode != MODE_PREPROCESS && !markers)
        return usage("-P is only valid with -E", NULL);
    if (sanitize != 0 && !trap)
        return usage("-fsanitize needs -fsanitize-trap=all: slopcc has no sanitizer runtime "
                     "library, its checks trap (docs/slopcc/README.md §16)", NULL);
    if (passes_given && !optimise)
        return usage("--opt-passes selects the transformations of -O1, which is not given",
                     NULL);
    if (mode == MODE_SYNTAX && output != NULL)
        return usage("-o is not valid with -fsyntax-only (it writes no output)", NULL);
    if (input == NULL)
        return usage("no input file", NULL);
    if (mode != MODE_PREPROCESS && pp_is_assembly(input))
        return usage("only -E reads assembly source (.S)", input);
    if (mode == MODE_OBJECT && is_asm_text(input))
        return usage("-c compiles C; assemble a .s file with slopas", input);
    if ((mode == MODE_ASM || mode == MODE_OBJECT) && output == NULL &&
        (output = output_name(pp, input, mode == MODE_ASM ? ".s" : ".o")) == NULL)
        return 1;
    if (output != NULL && same_file(output, input))
        return usage("the output file is the input file", output);

    pp->assembly = pp_is_assembly(input);
    if (pp_push_file(pp, input) < 0)
        return 1;
    if (cmd.len != 0 && pp_push_command_line(pp, cmd.data, cmd.len) < 0)
        return 1;
    if (pp_push_predefined(pp) < 0)
        return 1;
    if (mode == MODE_PREPROCESS) {
        if (pp_write_text(pp, &out, markers) < 0 || pp->errors != 0)
            return 1;
    } else if (mode == MODE_DUMP_TREE) {
        if (cc_parse(pp, &parser) < 0 || pp->errors != 0 || cc_dump(&parser, &out) < 0 ||
            pp->errors != 0)
            return 1;
    } else {
        if (cc_parse(pp, &parser) < 0 || pp->errors != 0 || cc_sema(&parser, &sema) < 0 ||
            pp->errors != 0)
            return 1;
        if (mode == MODE_SYNTAX)
            return 0;
        if (mode == MODE_OBJECT)
            return write_object(sema, &out, input, output, sanitize, optimise ? passes : 0);
        return write_result(sema, &out, output, mode, sanitize, optimise ? passes : 0);
    }

    {
        struct sink k;

        k.path = output;
        k.fd = -1;
        k.created = 0;
        k.failed = 0;
        return sink_close(&k, out.len == 0 || sink_write(&k, out.data, out.len) == 0);
    }
}

int main(int argc, char **argv)
{
    struct pp pp;
    int rc;

    if (pp_init(&pp, PP_DEFAULT_MEMORY, stderr) < 0) {
        pp_release(&pp);
        return 1;
    }
    rc = run(&pp, argc, argv);
    pp_release(&pp);
    if (fflush(stdout) != 0)
        rc = 1;
    return rc;
}
