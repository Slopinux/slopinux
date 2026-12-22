/* Exercise the real listing and notices with a short, private browser root. */
#define FILES_ROOT "."
#include "../../slopgfx/files.c"

static int set_text(unsigned row, const char *text)
{
    uint16_t value[TEXT_LIMIT+1];
    return field_decode(value, text) || files_set(row, value);
}

void test_directories(void (*check)(int, const char *))
{
    if (set_text(0, "/") || list->count != 6) {
        check(0, "load SlopFiles fixture");
        return;
    }
    check(!strcmp(list->items[0].name, "b") && !strcmp(list->items[1].name, "many") &&
          !strcmp(list->items[2].name, "search") && !strcmp(list->items[3].name, "z") &&
          !strcmp(list->items[4].name, "a") && list->items[4].size == 3 &&
          !strcmp(list->items[5].name, "link") && list->items[5].type == DT_LNK,
          "directories first, names sorted within each group, links listed as links");
    struct listing *saved = list;
    check(!set_text(1, "a") && set_text(0, "relative") && set_text(0, "/../") &&
          set_text(0, "//") && set_text(0, "/missing") && set_text(0, "/link") &&
          set_text(0, "/link/child") && list == saved && !strcmp(path, "/") &&
          selected == 4 && files_snapshot()->line[1][0] == 'a' && !set_text(1, "z"),
          "invalid paths and symlinks preserve the listing and selection");
    if (geteuid())
        check(set_text(0, "/search") && !set_text(0, "/search/child"),
              "a search-only directory permits traversal but not listing");
    else
        (void)printf("SlopFiles: SKIP search-only permissions as root\n");
    check(!set_text(0, "/z") && list->count == 2, "load long child names");
    navigate(28, 1);
    check(strlen(path) == TEXT_LIMIT && !files_action(FILES_UP),
          "Enter accepts exactly 64 cells");
    navigate(107, 1);
    navigate(28, 1);
    check(notice && !strcmp(notice, "Path too long") && !strcmp(path, "/z"),
          "Enter reports a 65-cell path without leaving the folder");
    check(!set_text(0, "/many") && list->count == 512 && !list->skipped,
          "512 entries fit without truncation");
    check(!mkdir("many/extra", 0700) && !files_action(FILES_REFRESH) &&
          list->count == 512 && list->skipped, "513 entries give a partial listing");
    check(!mkdir("b/parent", 0700) && !mkdir("b/parent/child", 0700) &&
          !set_text(0, "/b/parent/child") && !rmdir("b/parent/child") &&
          !rmdir("b/parent") && files_action(FILES_REFRESH) < 0 &&
          !strcmp(path, "/b/parent/child") && !files_action(FILES_UP) && !strcmp(path, "/b"),
          "Up skips two removed levels to the surviving ancestor");
    check(!files_action(FILES_UP) && !strcmp(path, "/") &&
          files_action(FILES_UP) < 0, "Up reaches root and stops there");
}
