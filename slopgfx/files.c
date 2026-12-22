/* One read-only browser per client process. Never follow symlinks. */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "fields.h"
#include "font.h"
#include "terminal.h"
#include "widgets.h"

#ifndef FILES_ROOT
#define FILES_ROOT "/"
#endif

enum { MAX_ITEMS = 512, BYTES = 2*TEXT_LIMIT+1, TOP = 40, ROW = 22 };
struct item {
    char name[BYTES];
    unsigned type;
    off_t size;
};
struct listing {
    struct item items[MAX_ITEMS];
    unsigned count, skipped;
};
static struct listing buffers[2], *list = buffers;
static struct field_text view;
static char path[BYTES];
static unsigned selected, first;
static const char *notice;

const struct field_text *files_snapshot(void)
{
    return &view;
}

static int directory(const char *name)
{
    if (*name != '/')
        return -1;
    const int flags = O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC;
    int fd = open(FILES_ROOT, flags | (name[1] ? O_PATH : O_RDONLY));
    for (const char *p = name+1; fd >= 0 && *p;) {
        const char *end = strchr(p, '/');
        size_t n = end ? (size_t)(end-p) : strlen(p);
        char part[BYTES];
        if (!n || n >= sizeof part || (end && !end[1]) ||
            (n == 1 && *p == '.') || (n == 2 && !memcmp(p, "..", 2))) {
            (void)close(fd);
            return -1;
        }
        memcpy(part, p, n);
        part[n] = 0;
        int next = openat(fd, part, flags | (end ? O_PATH : O_RDONLY));
        if (close(fd)) {
            if (next >= 0)
                (void)close(next);
            return -1;
        }
        fd = next;
        p += n + (end != NULL);
    }
    return fd;
}

static int before(const struct item *a, const struct item *b)
{
    if ((a->type == DT_DIR) != (b->type == DT_DIR))
        return a->type == DT_DIR;
    return strcmp(a->name, b->name) < 0;
}

static int scan(const char *name, struct listing *out)
{
    int fd = directory(name);
    if (fd < 0)
        return -1;
    DIR *dir = fdopendir(fd);
    if (!dir) {
        (void)close(fd);
        return -1;
    }
    out->count = out->skipped = 0;
    int failed = 0;
    for (;;) {
        errno = 0;
        struct dirent *e = readdir(dir);
        if (!e) {
            failed = errno != 0;
            break;
        }
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        if (out->count + out->skipped == MAX_ITEMS) {
            out->skipped++;
            break;
        }
        uint16_t cells[TEXT_LIMIT+1];
        struct stat st;
        if (field_decode(cells, e->d_name) ||
            fstatat(fd, e->d_name, &st, AT_SYMLINK_NOFOLLOW)) {
            out->skipped++;
            continue;
        }
        struct item entry = {.type = S_ISDIR(st.st_mode) ? DT_DIR :
            S_ISREG(st.st_mode) ? DT_REG : S_ISLNK(st.st_mode) ? DT_LNK : DT_UNKNOWN,
            .size = st.st_size};
        memcpy(entry.name, e->d_name, strlen(e->d_name)+1);
        unsigned i = out->count++;
        while (i && before(&entry, &out->items[i-1])) {
            out->items[i] = out->items[i-1];
            i--;
        }
        out->items[i] = entry;
    }
    return closedir(dir) || failed ? -1 : 0;
}

static void select_item(unsigned i)
{
    selected = i;
    notice = NULL;
    field_decode(view.line[1], list->count ? list->items[i].name : "");
}

static int visit(const char *name)
{
    struct listing *next = list == buffers ? buffers+1 : buffers;
    uint16_t cells[TEXT_LIMIT+1];
    if (field_decode(cells, name)) {
        notice = "Path too long";
        return -1;
    }
    if (scan(name, next)) {
        notice = "Cannot open directory";
        return -1;
    }
    list = next;
    memmove(path, name, strlen(name)+1);
    memcpy(view.line[0], cells, sizeof cells);
    first = 0;
    select_item(0);
    return 0;
}

int files_set(unsigned row, const uint16_t *value)
{
    if (row > 1 || !field_valid(value))
        return -1;
    char name[BYTES];
    unsigned n = 0;
    for (; *value; value++) {
        if (*value >= 128)
            name[n++] = (char)(0xc0 | (*value>>6));
        name[n++] = (char)(*value < 128 ? *value : 0x80 | (*value&63));
    }
    name[n] = 0;
    if (!row)
        return visit(name);
    for (unsigned i = 0; i < list->count; i++)
        if (!strcmp(name, list->items[i].name)) {
            select_item(i);
            return 0;
        }
    notice = "Item not found";
    return -1;
}

int files_action(unsigned action)
{
    char target[BYTES];
    if (action == FILES_REFRESH)
        return visit(path[0] ? path : "/");
    if (action != FILES_UP || !path[1])
        return -1;
    memcpy(target, path, strlen(path)+1);
    do {
        char *slash = strrchr(target, '/');
        if (!slash)
            return -1;
        slash[slash == target] = 0;
        if (!visit(target))
            return 0;
    } while (target[1]);
    return -1;
}

static void navigate(unsigned code, unsigned rows)
{
    char target[BYTES];
    unsigned n = list->count;
    if (code == 14 || code == 63) {
        files_action(code == 14 ? FILES_UP : FILES_REFRESH);
    } else if (n && code == 28) {
        const struct item *item = &list->items[selected];
        if (item->type != DT_DIR) {
            notice = "Only folders can be opened";
            return;
        }
        int used = snprintf(target, sizeof target, "%s%s%s", path,
                            path[1] ? "/" : "", item->name);
        if (used < 0 || (size_t)used >= sizeof target)
            notice = "Path too long";
        else
            visit(target);
    } else if (n) {
        unsigned step = code == 104 || code == 109 ? rows : 1;
        if (code == 103 || code == 104)
            select_item(selected > step ? selected-step : 0);
        if (code == 108 || code == 109)
            select_item(selected+step < n ? selected+step : n-1);
        if (code == 102 || code == 107)
            select_item(code == 102 ? 0 : n-1);
    }
}

static void label(struct gfx_surface *s, const uint16_t *text, unsigned x,
                  unsigned y, unsigned end)
{
    while (*text && x+CELL_W <= end) {
        term_glyph(s, *text++, x, y, 0xffffff);
        x += CELL_W;
    }
}

int files_frame(struct gfx_surface *s, struct message m, unsigned *state)
{
    (void)state;
    if (!path[0])
        visit("/");
    unsigned rows = (s->height-TOP-28)/ROW;
    struct ui_button up = {"files/main/up", "Up", 6, 5, 44, 28, 0x344968, 0xffffff, 2, !!path[1]};
    struct ui_button refresh = {"files/main/refresh", "F5", 54, 5, 44, 28, 0x344968, 0xffffff, 2, 1};
    if (m.op == ACTIVATE || m.op == FIELD_KEY)
        navigate(m.op == ACTIVATE ? 28 : m.x, rows);
    if (m.op == PRESS) {
        if (ui_hit(&up, m.x, m.y))
            navigate(14, rows);
        else if (ui_hit(&refresh, m.x, m.y))
            navigate(63, rows);
        else if (m.y >= TOP && m.y < TOP+rows*ROW) {
            unsigned i = first+(m.y-TOP)/ROW;
            if (i < list->count) {
                if (i == selected)
                    navigate(28, rows);
                else
                    select_item(i);
            }
        }
    }
    if (selected < first)
        first = selected;
    if (selected >= first+rows)
        first = selected-rows+1;
    /* Hit testing used the previous frame. Draw the new directory's state. */
    up.enabled = !!path[1];
    gfx_fill(s, 0x192640);
    ui_draw_button(s, &up);
    ui_draw_button(s, &refresh);
    unsigned offset = 0;
    while (offset < TEXT_LIMIT && view.line[0][offset])
        offset++;
    unsigned cols = (s->width-114)/CELL_W;
    label(s, view.line[0]+(offset > cols ? offset-cols : 0), 106, 11, s->width-8);
    for (unsigned i = first; i < list->count && i-first < rows; i++) {
        const struct item *item = &list->items[i];
        unsigned y = TOP+(i-first)*ROW;
        gfx_fill_rect(s, 4, y, s->width-8, ROW, i == selected ? 0x087f85 : 0x0b162b);
        const char *kind = item->type == DT_DIR ? "DIR" : item->type == DT_REG ? "FILE" :
                           item->type == DT_LNK ? "LINK" : "OTHER";
        gfx_draw_text(s, &gfx_font_5x7, kind, 10, y+7, 0x93c5fd, 1);
        uint16_t cells[TEXT_LIMIT+1];
        field_decode(cells, item->name);
        label(s, cells, 48, y+3, s->width-10);
    }
    char status[80];
    int len = snprintf(status, sizeof status, "%u/%u%s", list->count ? selected+1 : 0,
                       list->count, list->skipped ? " partial" : "");
    if (len < 0 || (size_t)len >= sizeof status)
        return -1;
    if (!notice && list->count && list->items[selected].type == DT_REG)
        if (snprintf(status+len, sizeof status-len, "  %lld bytes",
                     (long long)list->items[selected].size) < 0)
            return -1;
    gfx_draw_text(s, &gfx_font_5x7, notice ? notice : status, 8, s->height-18, 0xffffff, 1);
    return 0;
}
