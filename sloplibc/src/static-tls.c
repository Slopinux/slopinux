/* x86_64 SysV static TLS, initial thread only (D-154). The kernel has
 * already mapped our static ET_EXEC at its linked virtual addresses. */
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

struct phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};
_Static_assert(sizeof(struct phdr) == 56, "ELF64 program header");

/* Only the initialized prefix must be backed by the executable. The .tbss
 * addresses in the image may overlap unrelated data; never copy them. */
static int image_readable(const struct phdr *headers, size_t count, const struct phdr *tls)
{
    if (tls->filesz == 0)
        return 1;
    for (size_t i = 0; i < count; i++) {
        const struct phdr *p = &headers[i];
        if (p->type == PT_LOAD && (p->flags & PF_R) && p->filesz <= p->memsz &&
            p->vaddr <= tls->vaddr && p->filesz >= tls->filesz &&
            tls->vaddr - p->vaddr <= p->filesz - tls->filesz &&
            p->offset <= tls->offset && tls->offset - p->offset == tls->vaddr - p->vaddr)
            return 1;
    }
    return 0;
}

static int install(const struct phdr *tls)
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
        return -1;
    span = (tls->memsz + align - 1) & ~(align - 1);
    tp_align = align < 16 ? 16 : align;
    if (span > INTPTR_MAX - sizeof(uintptr_t) ||
        tp_align - 1 > INTPTR_MAX - sizeof(uintptr_t) - span)
        return -1;
    length = span + tp_align - 1 + sizeof(uintptr_t);
    base = slop_syscall6(SLOP_SYS_mmap, 0, (long)length, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (slop_syscall_failed(base))
        return -1;
    /* The kernel gave us length contiguous, zero-filled bytes. Leave the
     * mapping alive for the lifetime of the initial thread. */
    tp = ((uintptr_t)base + span + tp_align - 1) & ~(tp_align - 1);
    if (tls->filesz != 0)
        memcpy((void *)(tp - span), (const void *)tls->vaddr, tls->filesz);
    *(uintptr_t *)tp = tp; /* %fs:0 is the thread pointer itself. */
    return slop_syscall2(SLOP_SYS_arch_prctl, ARCH_SET_FS, (long)tp) == 0 ? 0 : -1;
}

int slop_static_tls(const unsigned long *auxv)
{
    const struct phdr *headers = NULL, *tls = NULL;
    size_t count = 0, stride = 0;

    if (auxv == NULL)
        return -1;
    /* Kernel-provided initial stack; getauxval would touch errno on failure. */
    for (; auxv[0] != 0; auxv += 2) {
        if (auxv[0] == AT_PHDR)
            headers = (const struct phdr *)auxv[1];
        else if (auxv[0] == AT_PHENT)
            stride = auxv[1];
        else if (auxv[0] == AT_PHNUM)
            count = auxv[1];
    }
    if (headers == NULL || (uintptr_t)headers % _Alignof(struct phdr) ||
        stride != sizeof(*headers) || count == 0 || count > UINT16_MAX ||
        (uintptr_t)headers > UINTPTR_MAX - count * stride)
        return -1;
    for (size_t i = 0; i < count; i++) {
        if (headers[i].type == PT_TLS) {
            if (tls != NULL)
                return -1;
            tls = &headers[i];
        }
    }
    if (tls == NULL)
        return 0;
    if (tls->filesz > tls->memsz || tls->vaddr > UINTPTR_MAX - tls->filesz ||
        !image_readable(headers, count, tls))
        return -1;
    return install(tls);
}
