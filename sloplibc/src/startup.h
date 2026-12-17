#ifndef SLOP_STARTUP_H
#define SLOP_STARTUP_H

#include <stddef.h>
#include <stdint.h>

/* ELF64 program header from AT_PHDR; also used by the startup tests. */
struct slop_phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
};

/* Called from _start with the initial-stack pointers; never returns. */
void slop_start_main(long argc, char **argv, char **envp)
    __attribute__((noreturn));

/* Internal startup state; not part of the public headers yet. */
extern unsigned long *slop_auxv;

struct slop_tls {
    void *base;
    size_t length;
    uintptr_t tp;
};

/* Prepare an independent mapping without changing the caller's FS base.
 * Returns a negative errno on failure; a TLS-free image needs no mapping. */
int slop_tls_prepare(const unsigned long *auxv, struct slop_tls *out);

/* Initial thread only. No errno or other TLS accesses until this succeeds. */
int slop_static_tls(const unsigned long *auxv);

/* Run by exit() after the atexit handlers: stdio sets it to flush buffered output the
 * first time it buffers anything, so programs without stdio do not link it in. */
extern void (*slop_exit_flush)(void);
void slop_tls_destruct(void);

#endif
