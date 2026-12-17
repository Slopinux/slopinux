/* Reproducible fbdev workload. Only the dedicated bench command runs a timer. */
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <time.h>

#include "desktop.h"

enum { HZ = 60, FRAMES = 10*HZ, NS = 1000000000 };

static long now(int clock)
{
    struct timespec ts;
    if (clock_gettime(clock, &ts))
        return -1;
    return ts.tv_sec * NS + ts.tv_nsec;
}

static int until(long deadline)
{
    long t = now(CLOCK_MONOTONIC);
    if (t < 0)
        return -1;
    long delay = deadline-t;
    if (delay <= 0)
        return 0;
    struct timespec pause = {delay/NS, delay%NS};
    return nanosleep(&pause, NULL);
}

static int distribution(const char *label, long samples[FRAMES])
{
    for (int i = 1; i < FRAMES; i++) {
        long value = samples[i];
        int j = i;
        while (j && samples[j-1] > value) {
            samples[j] = samples[j-1];
            j--;
        }
        samples[j] = value;
    }
    return printf("bench: %s_us p50=%ld p95=%ld p99=%ld\n", label,
                  samples[299]/1000, samples[569]/1000, samples[593]/1000);
}

static int drag(struct desktop *d)
{
    long compose[FRAMES], latency[FRAMES], completion[FRAMES];
    int w = d->display.width, h = d->display.height;
    struct kms *k = d->kms;
    if (k) {
        unsigned n = d->scene.pending;
        scene_render(&d->scene);
        desktop_scanout(d, n, k->next, k->buffers[k->next]);
        if (kms_submit(k)) {
            if (kms_close(k))
                return 1;
            (void)puts("slopgfx: flip unavailable; fallback fbdev (unsynchronised)");
            k = NULL;
            scene_damage(&d->scene, (struct region){0,0,w,h});
        } else if (kms_wait(k))
            return 1;
    }
    if (!k)
        desktop_present(d);
    long idle = now(CLOCK_MONOTONIC);
    if (idle < 0 || until(idle+NS) || d->scene.pending || desktop_copy(d, 0))
        return 1;
    desktop_mouse(d, 1, 272, 1);
    desktop_mouse(d, 0, 0, 0);
    if (!d->grab)
        return 1;
    long cpu = now(CLOCK_PROCESS_CPUTIME_ID), start = now(CLOCK_MONOTONIC);
    if (cpu < 0 || start < 0)
        return 1;
    size_t pixels = 0;
    int late = 0;
    for (long i = 0; i < FRAMES; i++) {
        if (until(start+i*NS/HZ))
            return 1;
        long input = now(CLOCK_MONOTONIC);
        /* Triangle path stays within the 640x480 minimum work area. */
        int x = w/2 - (60-abs((int)(i%120)-60))*3;
        int y = h/2 - (50-abs((int)(i%100)-50))*2;
        desktop_mouse(d, 2, 0, x-d->x);
        desktop_mouse(d, 2, 1, y-d->y);
        desktop_mouse(d, 0, 0, 0);
        unsigned n = d->scene.pending;
        long before = now(CLOCK_MONOTONIC);
        scene_render(&d->scene);
        long after = now(CLOCK_MONOTONIC);
        pixels += k ? desktop_scanout(d, n, k->next, k->buffers[k->next]) :
                      desktop_copy(d, n);
        long end = now(CLOCK_MONOTONIC);
        if (input < 0 || before < input || after < before || end < after)
            return 1;
        compose[i] = after-before;
        latency[i] = end-input;
        if (k) {
            if (kms_submit(k) || kms_wait(k))
                return 1;
            end = now(CLOCK_MONOTONIC);
            if (end < input)
                return 1;
            completion[i] = end-input;
        }
        late += end > start+(i+1)*NS/HZ;
    }
    if (until(start+10L*NS))
        return 1;
    long end_cpu = now(CLOCK_PROCESS_CPUTIME_ID), finish = now(CLOCK_MONOTONIC);
    if (end_cpu < cpu || finish < start ||
        printf("bench: %s %dx%d windows=8 stopped=1 idle_pixels=0 frames=%d\n",
               k ? "kms" : "fbdev",w,h,FRAMES) < 0 ||
        printf("bench: elapsed_us=%ld cpu_us=%ld copied_pixels=%zu late=%d\n",
               (finish-start)/1000, (end_cpu-cpu)/1000, pixels, late) < 0 ||
        distribution("compose", compose) < 0 || distribution("input_to_copy", latency) < 0 ||
        (k && distribution("input_to_event", completion) < 0) ||
        fflush(stdout))
        return 1;
    return 0;
}

int desktop_bench(struct desktop *d, struct peer peers[2])
{
    for (unsigned i = 0; i < 2; i++) {
        struct pollfd fd = {peers[i].fd, POLLIN, 0};
        for (int j = 0; j < 2; j++)
            if (poll(&fd, 1, 3000) != 1 || fd.revents != POLLIN ||
                peer_dispatch(&peers[i], d, i+1))
                return 1;
    }
    int status;
    if (kill(peers[0].pid, SIGSTOP) ||
        waitpid(peers[0].pid, &status, WUNTRACED) != peers[0].pid)
        return 1;
    if (!WIFSTOPPED(status)) {
        peers[0].pid = 0;
        return 1;
    }
    if (peer_activate(&peers[0]))
        return 1;
    /* Six distinct retained snapshots behind the live front counter. */
    struct window top = d->scene.stack[2];
    size_t bytes = (size_t)top.image.width * top.image.height * sizeof(uint32_t);
    unsigned char *storage = malloc(6*bytes);
    if (!storage)
        return 1;
    int result = 1;
    if (scene_remove(&d->scene, top.id))
        goto out;
    for (int i = 0; i < 6; i++) {
        struct window layer = top;
        layer.id = 4+i;
        layer.x -= 36*(6-i);
        layer.y -= 24*(6-i);
        layer.image.pixels = memcpy(storage + i*bytes, top.image.pixels, bytes);
        layer.image.capacity = bytes / sizeof(uint32_t);
        if (scene_put(&d->scene, layer))
            goto out;
    }
    if (!scene_put(&d->scene, top))
        result = drag(d);
out:
    free(storage);
    return result;
}
