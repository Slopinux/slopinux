#include <string.h>

#include "app.h"
#include "terminal.h"
#include "fields.h"
#include "pad.h"

const struct application catalogue[APP_COUNT] = {
    {"counter", "Counter", counter_frame},
    {"palette", "Palette", palette_frame},
    {"bars", "Color Bars", demo_frame},
    {"terminal", "slopsh", terminal_frame},
    {"fields", "Text Fields", fields_frame},
    {"files", "SlopFiles", files_frame},
    {"pad", "SlopPad", pad_frame},
};

const struct session default_session = {.apps = {&catalogue[0], &catalogue[0]}};

const struct application *app_find(const char *name)
{
    for (unsigned i = 0; i < sizeof catalogue / sizeof catalogue[0]; i++)
        if (!strcmp(name, catalogue[i].name))
            return &catalogue[i];
    return NULL;
}

int session_parse(struct session *session, int count, char **names)
{
    struct session result = {0};
    if (count == 2 && !strcmp(names[0], "--live") && !strcmp(names[1], "terminal")) {
        result.live = 1;
        names++;
        count--;
    }
    if (count > 0 && !strcmp(names[0], "--kms")) {
        result.kms = 1;
        names++;
        count--;
    }
    if (count >= 3 && (!strcmp(names[0], "--control") || !strcmp(names[0], "--observe"))) {
        if ((strcmp(names[1], "1") && strcmp(names[1], "2")) ||
            !names[2][0] || strlen(names[2]) > 4096)
            return -1;
        result.invoke = !strcmp(names[0], "--control");
        result.target = names[1][0]-'0';
        result.script = names[2];
        names += 3;
        count -= 3;
    }
    if (count < 0 || count > 2)
        return -1;
    if (!count)
        result.apps[0] = result.apps[1] = default_session.apps[0];
    for (int i = 0; i < count && i < 2; i++) {
        result.apps[i] = app_find(names[i]);
        if (!result.apps[i])
            return -1;
    }
    if (result.target && result.apps[result.target-1] != app_find("counter") &&
        result.apps[result.target-1] != app_find("fields") &&
        result.apps[result.target-1] != app_find("files") &&
        result.apps[result.target-1] != app_find("pad"))
        return -1;
    *session = result;
    return 0;
}
