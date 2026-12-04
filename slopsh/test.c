#include "shell.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/*
 * The `test` and `[` builtins (D-029), written from the POSIX `test` utility
 * description (XCU). The result depends on the number of arguments, so `test`
 * never has to guess whether an operand such as "-n" or "!" is an operator:
 *
 *   0 arguments  false
 *   1 argument   true if it is not empty
 *   2 arguments  `! X`, or a unary primary such as `-f FILE`
 *   3 arguments  a binary primary, then `! X Y`, then `( X )`
 *   4 arguments  `! X Y Z`, or `( X Y )`
 *
 * More than four arguments (the obsolescent `-a`, `-o` and nested parentheses)
 * are rejected; scripts combine tests with `&&`, `||` and `!` instead.
 * Results are 0 (true), 1 (false) and 2 (usage error).
 */

enum { TEST_TRUE = 0, TEST_FALSE = 1, TEST_ERROR = 2 };

struct test_run {
    const char *name;                  /* "test" or "[" for diagnostics */
};

static int error(const struct test_run *run, const char *what, const char *operand)
{
    (void)fprintf(stderr, "slopsh: %s: %s%s%s\n", run->name, operand ? operand : "",
                  operand ? ": " : "", what);
    return TEST_ERROR;
}

static int truth(int condition)
{
    return condition ? TEST_TRUE : TEST_FALSE;
}

static int negate(int result)
{
    return result == TEST_ERROR ? result : truth(result == TEST_FALSE);
}

/* An optionally signed decimal integer; anything else is a usage error. */
static int integer(const struct test_run *run, const char *text, long long *value)
{
    const char *digit = text;
    int negative = 0;
    unsigned long long magnitude = 0;
    const unsigned long long limit = 9223372036854775807ULL;   /* LLONG_MAX */

    if (*digit == '+' || *digit == '-')
        negative = *digit++ == '-';
    if (*digit == '\0')
        return error(run, "integer expected", text);
    for (; *digit != '\0'; digit++) {
        if (*digit < '0' || *digit > '9')
            return error(run, "integer expected", text);
        unsigned long long d = (unsigned long long)(*digit - '0');
        if (magnitude > (limit + (unsigned long long)negative - d) / 10)
            return error(run, "integer out of range", text);
        magnitude = magnitude * 10 + d;
    }
    if (negative)
        *value = magnitude > limit ? -(long long)limit - 1 : -(long long)magnitude;
    else
        *value = (long long)magnitude;
    return TEST_TRUE;
}

static int is_unary(const char *op)
{
    return op[0] == '-' && op[1] != '\0' && op[2] == '\0' &&
        strchr("bcdefghLnprSstuwxz", op[1]) != NULL;
}

static int unary(const struct test_run *run, const char *op, const char *operand)
{
    struct stat st;
    char kind = op[1];

    switch (kind) {
    case 'n':
        return truth(operand[0] != '\0');
    case 'z':
        return truth(operand[0] == '\0');
    case 't': {
        long long fd;
        if (integer(run, operand, &fd) != TEST_TRUE)
            return TEST_ERROR;
        return truth(fd >= 0 && fd <= 2147483647LL && sh_is_terminal((int)fd));
    }
    case 'r':
        return truth(access(operand, R_OK) == 0);
    case 'w':
        return truth(access(operand, W_OK) == 0);
    case 'x':
        return truth(access(operand, X_OK) == 0);
    case 'h':
    case 'L':
        return truth(lstat(operand, &st) == 0 && S_ISLNK(st.st_mode));
    default:
        break;
    }
    if (stat(operand, &st) < 0)
        return TEST_FALSE;
    switch (kind) {
    case 'b': return truth(S_ISBLK(st.st_mode));
    case 'c': return truth(S_ISCHR(st.st_mode));
    case 'd': return truth(S_ISDIR(st.st_mode));
    case 'e': return TEST_TRUE;
    case 'f': return truth(S_ISREG(st.st_mode));
    case 'g': return truth((st.st_mode & S_ISGID) != 0);
    case 'p': return truth(S_ISFIFO(st.st_mode));
    case 'S': return truth(S_ISSOCK(st.st_mode));
    case 's': return truth(st.st_size > 0);
    case 'u': return truth((st.st_mode & S_ISUID) != 0);
    default:  return TEST_ERROR;    /* unreachable: is_unary() lists the letters */
    }
}

static const char *const binary_ops[] = {
    "=", "!=", "<", ">", "-eq", "-ne", "-gt", "-ge", "-lt", "-le", "-ef", "-nt", "-ot"
};

static int is_binary(const char *op)
{
    for (size_t i = 0; i < sizeof binary_ops / sizeof binary_ops[0]; i++) {
        if (strcmp(op, binary_ops[i]) == 0)
            return 1;
    }
    return 0;
}

/* -1, 0 or 1 as the modification time of a is before, equal to or after b's. */
static int compare_mtime(const struct stat *a, const struct stat *b)
{
    if (a->st_mtim.tv_sec != b->st_mtim.tv_sec)
        return a->st_mtim.tv_sec < b->st_mtim.tv_sec ? -1 : 1;
    if (a->st_mtim.tv_nsec != b->st_mtim.tv_nsec)
        return a->st_mtim.tv_nsec < b->st_mtim.tv_nsec ? -1 : 1;
    return 0;
}

static int files(const char *op, const char *left, const char *right)
{
    struct stat a, b;
    int have_a = stat(left, &a) == 0;
    int have_b = stat(right, &b) == 0;

    if (strcmp(op, "-ef") == 0)
        return truth(have_a && have_b && a.st_dev == b.st_dev && a.st_ino == b.st_ino);
    if (strcmp(op, "-nt") == 0)
        return truth(have_a && (!have_b || compare_mtime(&a, &b) > 0));
    /* -ot */
    return truth(have_b && (!have_a || compare_mtime(&a, &b) < 0));
}

static int binary(const struct test_run *run, const char *left, const char *op,
                  const char *right)
{
    if (strcmp(op, "=") == 0)
        return truth(strcmp(left, right) == 0);
    if (strcmp(op, "!=") == 0)
        return truth(strcmp(left, right) != 0);
    if (strcmp(op, "<") == 0)          /* byte order: Slopinux has only the C locale */
        return truth(strcmp(left, right) < 0);
    if (strcmp(op, ">") == 0)
        return truth(strcmp(left, right) > 0);
    if (strcmp(op, "-ef") == 0 || strcmp(op, "-nt") == 0 || strcmp(op, "-ot") == 0)
        return files(op, left, right);

    long long a, b;
    if (integer(run, left, &a) != TEST_TRUE || integer(run, right, &b) != TEST_TRUE)
        return TEST_ERROR;
    switch (op[1] * 256 + op[2]) {
    case 'e' * 256 + 'q': return truth(a == b);
    case 'n' * 256 + 'e': return truth(a != b);
    case 'g' * 256 + 't': return truth(a > b);
    case 'g' * 256 + 'e': return truth(a >= b);
    case 'l' * 256 + 't': return truth(a < b);
    default:              return truth(a <= b);    /* -le */
    }
}

static int one(char **arg)
{
    return truth(arg[0][0] != '\0');
}

static int two(const struct test_run *run, char **arg)
{
    if (strcmp(arg[0], "!") == 0)
        return negate(one(arg + 1));
    if (is_unary(arg[0]))
        return unary(run, arg[0], arg[1]);
    return error(run, "unknown unary operator", arg[0]);
}

static int three(const struct test_run *run, char **arg)
{
    if (is_binary(arg[1]))
        return binary(run, arg[0], arg[1], arg[2]);
    if (strcmp(arg[0], "!") == 0)
        return negate(two(run, arg + 1));
    if (strcmp(arg[0], "(") == 0 && strcmp(arg[2], ")") == 0)
        return one(arg + 1);
    return error(run, "unknown binary operator", arg[1]);
}

static int evaluate(const struct test_run *run, char **arg, size_t count)
{
    switch (count) {
    case 0:
        return TEST_FALSE;
    case 1:
        return one(arg);
    case 2:
        return two(run, arg);
    case 3:
        return three(run, arg);
    case 4:
        if (strcmp(arg[0], "!") == 0)
            return negate(three(run, arg + 1));
        if (strcmp(arg[0], "(") == 0 && strcmp(arg[3], ")") == 0)
            return two(run, arg + 1);
        return error(run, "syntax error (four arguments)", NULL);
    default:
        return error(run, "too many arguments (combine tests with && and ||)", NULL);
    }
}

int sh_test(char **argv)
{
    struct test_run run = { argv[0] };
    size_t count = 0;

    while (argv[count + 1] != NULL)
        count++;
    if (strcmp(argv[0], "[") == 0) {
        if (count == 0 || strcmp(argv[count], "]") != 0)
            return error(&run, "missing ]", NULL);
        count--;
    }
    return evaluate(&run, argv + 1, count);
}
