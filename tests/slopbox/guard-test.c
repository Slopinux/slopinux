/*
 * Host unit test for slopbox's rm path guard. Keeping this out of the shell
 * suite means a guard regression cannot make the test delete the host root.
 */

#include <stdio.h>

#include "common.h"

static int failures;

static void expect(const char *path, int allowed)
{
    int result = box_safe_removal(path);

    if ((result == 0) != (allowed != 0)) {
        (void)fprintf(stderr,
                      "slopbox-guard-test: FAIL: '%s' returned %d, expected %s\n",
                      path, result, allowed ? "allowed" : "refused");
        failures++;
    }
}

int main(void)
{
    expect("/", 0);
    expect("//", 0);
    expect("///", 0);
    expect("/.", 0);
    expect("/./", 0);
    expect(".", 0);
    expect("./", 0);
    expect("..", 0);
    expect("../", 0);
    expect("foo/..", 0);
    expect("foo/../", 0);
    expect("foo/.", 0);
    expect("foo/./", 0);
    expect("./foo", 1);
    expect("foo", 1);
    expect("foo//", 1);
    expect("foo//bar", 1);
    expect("foo/bar/", 1);

    if (failures != 0) {
        (void)printf("slopbox-guard-test: FAIL (%d path checks)\n", failures);
        return 1;
    }
    (void)printf("slopbox-guard-test: PASS (18 path checks)\n");
    return 0;
}
