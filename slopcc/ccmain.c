/*
 * cc: C files to a program in one command (slopcc-001, docs/slopcc/README.md §21).
 *
 *   cc [-c] [-o OUTPUT] [-I DIR] [-D NAME[=VALUE]] [-U NAME] [-O0|-O1] FILE...
 *
 * -c   stop after compiling: each .c and .S file becomes an object, OUTPUT, or without -o
 *      the file's base name with .o in the current directory
 * -o   the output; without it a program is written to a.out
 * -I, -D, -U, -O0, -O1   given to slopcc as they are
 *
 * FILE is C source (.c), assembly source to preprocess (.S), an object (.o) or an archive
 * (.a). cc compiles and links nothing itself. It runs the tools of its own directory:
 *
 *   slopcc -c OPTIONS -I ROOT/include -o OBJECT FILE.c
 *   slopcc -E -P OPTIONS -I ROOT/include -o TEXT FILE.S, then slopas -o OBJECT TEXT
 *   slopld -static -o OUTPUT OBJECT... ROOT/lib/start.o ROOT/lib/libsloplibc.a
 *
 * ROOT is the directory above cc's own, which the kernel names in /proc/self/exe: so the
 * slopcc package works wherever it is installed, whatever link cc was started through.
 * slopcc itself keeps having no default include directories. The intermediate files are
 * anonymous files in memory (memfd_create(2)) that the tools open as /proc/self/fd/N, as
 * in slopcc -c (driver.c): they have no name, so nothing is left behind however cc ends.
 *
 * Exit status: 0 success, the status of the first tool that failed (nothing runs after
 * it), 1 when cc itself fails, 2 usage errors.
 */

#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#include "tool.h"

#define USAGE "usage: cc [-c] [-o output] [-I dir] [-D name[=value]] [-U name] [-O0|-O1] " \
              "file.c|file.S|file.o|file.a...\n"
#define EXE_PATH_MAX 4096      /* the longest path a system call takes, with its NUL */
#define EXIT_NOT_RUN 127       /* the child's status when it could not run the tool */

enum { KIND_C, KIND_ASM, KIND_LINK };

struct input {
    const char *path;
    int kind;
    const char *object;    /* what is linked, or with -c written */
    int in_memory;         /* the object is a file in memory */
};

struct cc {
    struct tool t;
    const char *tools;     /* cc's own directory, without a final '/' */
    const char *root;      /* the directory above it, the same way */
    char **options;        /* the options for slopcc, in order */
    size_t noptions;
    char **argv;           /* the command being put together */
    size_t argc;
};

static int usage(const char *why, const char *what)
{
    (void)fprintf(stderr, "cc: %s", why);
    if (what != NULL) {
        (void)fputs(": ", stderr);
        tool_put_escaped(stderr, what);
    }
    (void)putc('\n', stderr);
    (void)fputs(USAGE, stderr);
    return 2;
}

/* What a file in memory is, after a tool's message has named it by its number. */
static void note(const char *name, const char *what, const char *path)
{
    (void)fprintf(stderr, "cc: note: %s is %s ", name, what);
    tool_put_escaped(stderr, path);
    (void)putc('\n', stderr);
}

/* a followed by b; NULL after reporting the memory limit. */
static char *join(struct cc *c, const char *a, const char *b)
{
    size_t na = strlen(a), nb = strlen(b);
    char *p = tool_alloc(&c->t, na + nb + 1);

    if (p != NULL) {
        memcpy(p, a, na);
        memcpy(p + na, b, nb + 1);
    }
    return p;
}

/* Finds c->tools and c->root: 1, or 0 after a message. */
static int find_root(struct cc *c)
{
    static char exe[EXE_PATH_MAX];
    ssize_t n = readlink("/proc/self/exe", exe, sizeof exe);
    char *slash;

    if (n < 0) {
        tool_error(&c->t, "cannot find cc's own directory: /proc/self/exe: %s",
                   strerror(errno));
        return 0;
    }
    if (n == 0 || exe[0] != '/' || (size_t)n == sizeof exe) {
        tool_error(&c->t, "cannot find cc's own directory: /proc/self/exe is no usable path");
        return 0;
    }
    exe[n] = '\0';
    *strrchr(exe, '/') = '\0';
    c->tools = tool_strdup(&c->t, exe);
    slash = strrchr(exe, '/');
    if (slash != NULL)
        *slash = '\0';
    c->root = tool_strdup(&c->t, exe);
    return c->tools != NULL && c->root != NULL;
}

/* Adds a word to the command; run_tool() refuses to run one that lacks a word. */
static void word(struct cc *c, const char *s)
{
    c->argv[c->argc++] = tool_strdup(&c->t, s);
}

/* Runs the command, whose first word is a tool of cc's directory, with an empty
 * environment, and starts a new one. The tool's exit status, or 1 after a message. */
static int run_tool(struct cc *c)
{
    char *envp[] = { NULL };
    char *slash = join(c, c->tools, "/"), *path = NULL;
    int status;
    pid_t pid;

    c->argv[c->argc] = NULL;
    c->argc = 0;
    if (slash != NULL && c->argv[0] != NULL)
        path = join(c, slash, c->argv[0]);
    if (path == NULL || c->t.errors != 0)
        return 1;
    (void)fflush(stderr);
    pid = fork();
    if (pid < 0) {
        tool_error(&c->t, "cannot start %s: %s", path, strerror(errno));
        return 1;
    }
    if (pid == 0) {
        (void)execve(path, c->argv, envp);
        tool_error(&c->t, "cannot run %s: %s", path, strerror(errno));
        (void)fflush(stderr);
        _exit(EXIT_NOT_RUN);
    }
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) {
            tool_error(&c->t, "cannot wait for %s: %s", path, strerror(errno));
            return 1;
        }
    }
    if (!WIFEXITED(status)) {
        tool_error(&c->t, "%s was killed by signal %d", path, WTERMSIG(status));
        return 1;
    }
    return WEXITSTATUS(status) == EXIT_NOT_RUN ? 1 : WEXITSTATUS(status);
}

/* A new file in memory: its descriptor and the name the tools open it by; -1 after a
 * message. */
static int memory_file(struct cc *c, const char **name)
{
    char text[40];
    int fd = memfd_create("cc", 0);

    if (fd < 0) {
        tool_error(&c->t, "cannot create a file in memory: %s", strerror(errno));
        return -1;
    }
    (void)snprintf(text, sizeof text, "/proc/self/fd/%d", fd);
    *name = tool_strdup(&c->t, text);
    if (*name == NULL) {
        (void)close(fd);
        return -1;
    }
    return fd;
}

/* Runs slopcc on a source file; `mode` is "-c" or "-E". */
static int run_slopcc(struct cc *c, const char *mode, const char *output, const char *path)
{
    char *include = join(c, c->root, "/include");
    size_t i;

    if (include == NULL)
        return 1;
    word(c, "slopcc");
    word(c, mode);
    if (strcmp(mode, "-E") == 0)
        word(c, "-P");
    for (i = 0; i < c->noptions; i++)
        word(c, c->options[i]);
    word(c, "-I");
    word(c, include);
    word(c, "-o");
    word(c, output);
    word(c, path);
    return run_tool(c);
}

/* Makes in->object from a .c or .S file; the status cc exits with if it is not 0. */
static int compile(struct cc *c, const struct input *in)
{
    const char *text;
    int fd, rc;

    if (in->kind == KIND_C)
        return run_slopcc(c, "-c", in->object, in->path);
    fd = memory_file(c, &text);
    if (fd < 0)
        return 1;
    rc = run_slopcc(c, "-E", text, in->path);
    if (rc == 0) {
        word(c, "slopas");
        word(c, "-o");
        word(c, in->object);
        word(c, text);
        rc = run_tool(c);
        if (rc != 0)
            note(text, "the preprocessed", in->path);
    }
    (void)close(fd);
    return rc;
}

static int link_program(struct cc *c, const struct input *inputs, size_t n, const char *output)
{
    char *start = join(c, c->root, "/lib/start.o");
    char *library = join(c, c->root, "/lib/libsloplibc.a");
    size_t i;
    int rc;

    if (start == NULL || library == NULL)
        return 1;
    word(c, "slopld");
    word(c, "-static");
    word(c, "-o");
    word(c, output);
    for (i = 0; i < n; i++)
        word(c, inputs[i].object);
    word(c, start);
    word(c, library);
    rc = run_tool(c);
    for (i = 0; rc != 0 && i < n; i++) {
        if (inputs[i].in_memory)
            note(inputs[i].object, "the object of", inputs[i].path);
    }
    return rc;
}

/* The KIND_ of a file by the end of its name, -1 for any other name. */
static int kind_of(const char *path)
{
    size_t n = strlen(path);

    if (n < 2 || path[n - 2] != '.')
        return -1;
    switch (path[n - 1]) {
    case 'c': return KIND_C;
    case 'S': return KIND_ASM;
    case 'o':
    case 'a': return KIND_LINK;
    default: return -1;
    }
}

/* The object -c writes without -o: the base name of a .c or .S file with .o. */
static const char *object_name(struct cc *c, const char *path)
{
    const char *slash = strrchr(path, '/');
    char *name = tool_strdup(&c->t, slash != NULL ? slash + 1 : path);

    if (name != NULL)
        name[strlen(name) - 1] = 'o';
    return name;
}

/* 1 if writing `output` would replace no input file; 0 after a message. slopcc and
 * slopld check their own inputs only, and a linked .c file is not one of slopld's. */
static int check_output(struct cc *c, const char *output, const struct input *inputs, size_t n)
{
    struct tool_target out, in;
    size_t i;

    if (!tool_target_of(&c->t, output, &out))
        return 0;
    for (i = 0; i < n; i++) {
        if (!tool_target_of(&c->t, inputs[i].path, &in))
            return 0;
        if (tool_same_target(&out, &in)) {
            tool_error(&c->t, "cannot write %s: it is the input %s", output, inputs[i].path);
            return 0;
        }
    }
    return 1;
}

/* Names every object of -c before the first is written: 1, or 0 after a message. */
static int name_objects(struct cc *c, struct input *inputs, size_t n, const char *output)
{
    size_t i, j;

    for (i = 0; i < n; i++) {
        inputs[i].object = output != NULL ? output : object_name(c, inputs[i].path);
        if (inputs[i].object == NULL || !check_output(c, inputs[i].object, inputs, n))
            return 0;
        for (j = 0; j < i; j++) {
            if (strcmp(inputs[i].object, inputs[j].object) == 0) {
                tool_error(&c->t, "%s and %s would both be written to %s", inputs[j].path,
                           inputs[i].path, inputs[i].object);
                return 0;
            }
        }
    }
    return 1;
}

int main(int argc, char **argv)
{
    static struct cc c;
    struct sigaction dfl;
    struct input *inputs;
    const char *output = NULL;
    size_t n = 0, i;
    int compile_only = 0, a, rc;

    tool_init(&c.t, "cc", stderr, TOOL_ARENA_LIMIT);
    inputs = tool_array(&c.t, (size_t)argc + 1, sizeof *inputs);
    c.options = tool_array(&c.t, (size_t)argc + 1, sizeof *c.options);
    /* no command has more than 12 words beside those of cc's own command line */
    c.argv = tool_array(&c.t, (size_t)argc + 12, sizeof *c.argv);
    if (inputs == NULL || c.options == NULL || c.argv == NULL)
        return 1;
    for (a = 1; a < argc; a++) {
        char *arg = argv[a];

        if (arg[0] != '-') {
            inputs[n].path = arg;
            inputs[n].kind = kind_of(arg);
            if (inputs[n].kind < 0)
                return usage("not a .c, .S, .o or .a file", arg);
            n++;
        } else if (strcmp(arg, "-c") == 0) {
            compile_only = 1;
        } else if (strcmp(arg, "-O0") == 0 || strcmp(arg, "-O1") == 0) {
            c.options[c.noptions++] = arg;
        } else if (arg[1] == 'I' || arg[1] == 'D' || arg[1] == 'U' || arg[1] == 'o') {
            char *value = arg[2] != '\0' ? arg + 2 : a + 1 < argc ? argv[++a] : NULL;

            if (value == NULL || value[0] == '\0')
                return usage("missing value for option", arg);
            if (arg[1] == 'o') {
                if (output != NULL)
                    return usage("more than one -o", value);
                output = value;
            } else {
                c.options[c.noptions++] = arg;
                if (value != arg + 2)
                    c.options[c.noptions++] = value;
            }
        } else {
            return usage("unknown option", arg);
        }
    }
    if (n == 0)
        return usage("no input files", NULL);
    if (compile_only) {
        for (i = 0; i < n; i++) {
            if (inputs[i].kind == KIND_LINK)
                return usage("-c takes .c and .S files only", inputs[i].path);
        }
        if (output != NULL && n > 1)
            return usage("-c with -o takes one file", inputs[1].path);
    } else if (output == NULL) {
        output = "a.out";
    }

    /* A caller may have left SIGCHLD ignored; the kernel would then discard the tools'
     * statuses and waitpid() fail. */
    memset(&dfl, 0, sizeof dfl);
    dfl.sa_handler = SIG_DFL;
    if (sigaction(SIGCHLD, &dfl, NULL) < 0) {
        tool_error(&c.t, "cannot set SIGCHLD: %s", strerror(errno));
        return 1;
    }
    if (!find_root(&c))
        return 1;
    if (compile_only ? !name_objects(&c, inputs, n, output) : !check_output(&c, output, inputs, n))
        return 1;
    for (i = 0; i < n; i++) {
        if (inputs[i].kind == KIND_LINK) {
            inputs[i].object = inputs[i].path;
            continue;
        }
        if (!compile_only) {
            if (memory_file(&c, &inputs[i].object) < 0)
                return 1;
            inputs[i].in_memory = 1;
        }
        rc = compile(&c, &inputs[i]);
        if (rc != 0)
            return rc;
    }
    rc = compile_only ? 0 : link_program(&c, inputs, n, output);
    tool_release(&c.t);
    return rc;
}
