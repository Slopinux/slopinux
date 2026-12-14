/* x86_64 SysV static TLS (D-154, D-156). The kernel has
 * already mapped our static ET_EXEC at its linked virtual addresses. */
#include <errno.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <sys/auxv.h>
#include <sys/mman.h>

#include "slop_syscall.h"
#include "startup.h"

#define PT_LOAD 1
#define PT_TLS 7
#define PF_R 4
#define ARCH_SET_FS 0x1002

_Static_assert(sizeof(struct slop_phdr) == 56, "ELF64 program header");

/* Only the initialized prefix must be backed by the executable. The .tbss
 * addresses in the image may overlap unrelated data; never copy them. */
static int image_readable(const struct slop_phdr *headers, size_t count,
                          const struct slop_phdr *tls)
{
    if (tls->filesz == 0)
        return 1;
    for (size_t i = 0; i < count; i++) {
        const struct slop_phdr *p = &headers[i];
        if (p->type == PT_LOAD && (p->flags & PF_R) && p->filesz <= p->memsz &&
            p->vaddr <= tls->vaddr && p->filesz >= tls->filesz &&
            tls->vaddr - p->vaddr <= p->filesz - tls->filesz &&
            p->offset <= tls->offset && tls->offset - p->offset == tls->vaddr - p->vaddr)
            return 1;
    }
    return 0;
}

static int prepare_image(const struct slop_phdr *tls, struct slop_tls *out)
{
    size_t align = tls->align ? tls->align : 1;
    size_t span, tp_align, length;
    uintptr_t tp;
    long base;

    /* GNU ld local-exec offsets are relative to the end of the rounded
     * segment. Align the thread pointer separately: changing span for a
     * one-byte variable would put it at the wrong negative offset. */
    if ((align & (align - 1)) || (tls->vaddr & (align - 1)) ||
        tls->memsz > SIZE_MAX - (align - 1))
        return -EINVAL;
    span = (tls->memsz + align - 1) & ~(align - 1);
    tp_align = align < 16 ? 16 : align;
    if (span > INTPTR_MAX - sizeof(uintptr_t) ||
        tp_align - 1 > INTPTR_MAX - sizeof(uintptr_t) - span)
        return -ENOMEM;
    length = span + tp_align - 1 + sizeof(uintptr_t);
    base = slop_syscall6(SLOP_SYS_mmap, 0, (long)length, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (slop_syscall_failed(base))
        return (int)base;
    /* The kernel gave us length contiguous, zero-filled bytes. */
    tp = ((uintptr_t)base + span + tp_align - 1) & ~(tp_align - 1);
    if (tls->filesz != 0)
        memcpy((void *)(tp - span), (const void *)tls->vaddr, tls->filesz);
    *(uintptr_t *)tp = tp; /* %fs:0 is the thread pointer itself. */
    *out = (struct slop_tls){(void *)base, length, tp};
    return 0;
}

int slop_tls_prepare(const unsigned long *auxv, struct slop_tls *out)
{
    const struct slop_phdr *headers = NULL, *tls = NULL;
    size_t count = 0, stride = 0;

    if (auxv == NULL || out == NULL)
        return -EINVAL;
    /* Kernel-provided initial stack; getauxval would touch errno on failure. */
    for (; auxv[0] != 0; auxv += 2) {
        if (auxv[0] == AT_PHDR)
            headers = (const struct slop_phdr *)auxv[1];
        else if (auxv[0] == AT_PHENT)
            stride = auxv[1];
        else if (auxv[0] == AT_PHNUM)
            count = auxv[1];
    }
    if (headers == NULL || (uintptr_t)headers % _Alignof(struct slop_phdr) ||
        stride != sizeof(*headers) || count == 0 || count > UINT16_MAX ||
        (uintptr_t)headers > UINTPTR_MAX - count * stride)
        return -EINVAL;
    for (size_t i = 0; i < count; i++) {
        if (headers[i].type == PT_TLS) {
            if (tls != NULL)
                return -EINVAL;
            tls = &headers[i];
        }
    }
    if (tls == NULL) {
        *out = (struct slop_tls){0};
        return 0;
    }
    if (tls->filesz > tls->memsz || tls->vaddr > UINTPTR_MAX - tls->filesz ||
        !image_readable(headers, count, tls))
        return -EINVAL;
    return prepare_image(tls, out);
}

int slop_static_tls(const unsigned long *auxv)
{
    struct slop_tls tls;

    if (slop_tls_prepare(auxv, &tls) != 0)
        return -1;
    if (tls.base == NULL)
        return 0;
    return slop_syscall2(SLOP_SYS_arch_prctl, ARCH_SET_FS, (long)tls.tp) == 0 ? 0 : -1;
}
