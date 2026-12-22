/*
 * qemu-insn-count: a QEMU TCG plugin that counts the guest instructions a program
 * executes under QEMU's user-mode emulator (qemu-x86_64). A build-time tool, never part
 * of an image: it measures slopcc's optimisation gain (14l, docs/slopcc/README.md §18,
 * D-151), built and run by scripts/count-insns.sh.
 *
 * Every translated instruction gets an inline "add 1" on a per-vCPU counter, so an
 * instruction is counted each time it executes, also when a block is left part way.
 * A rep-prefixed string instruction is one instruction however many times it repeats.
 * At exit the sum of the counters is written through QEMU's log ("insns: N", with
 * `-d plugin -D FILE` to a file). One process: after a fork the child would print a
 * count of its own that includes the parent's instructions before the fork.
 *
 * QEMU's own header, qemu-plugin.h, includes <glib.h>, which the project's flags cannot
 * find (`make analyze` compiles every *.c with them), so this file declares the few
 * items of the plugin API (version 7) it uses, as QEMU documents them. Compiled with
 * QIC_CHECK_HEADER, it includes the installed qemu-plugin.h first: then the compiler
 * checks that every function and type declared here is compatible with QEMU's, and the
 * static assertions check the API version, the layout of qemu_plugin_u64 and the
 * operation code (make qemu-insn-count-check).
 *
 * Takes no arguments. Uses no C library: QEMU resolves the qemu_plugin_* functions
 * when it loads the plugin.
 */

#include <stddef.h>
#include <stdint.h>

#ifdef QIC_CHECK_HEADER
#include <qemu-plugin.h>
#endif

#define QIC_EXPORT __attribute__((visibility("default")))
#define QIC_API_VERSION 7

struct qemu_plugin_tb;
struct qemu_plugin_insn;
struct qemu_plugin_scoreboard;

/* What a qemu_plugin_u64 holds: a scoreboard and the offset of a uint64_t in each of
 * its per-vCPU entries. */
struct qic_u64 {
    struct qemu_plugin_scoreboard *score;
    size_t offset;
};

#ifndef QEMU_PLUGIN_VERSION
typedef struct qemu_info_t qemu_info_t;
typedef struct {
    struct qemu_plugin_scoreboard *score;
    size_t offset;
} qemu_plugin_u64;
enum qemu_plugin_op {
    QEMU_PLUGIN_INLINE_ADD_U64,
    QEMU_PLUGIN_INLINE_STORE_U64
};
#else
_Static_assert(QEMU_PLUGIN_VERSION == QIC_API_VERSION, "QEMU's plugin API version");
_Static_assert(sizeof(qemu_plugin_u64) == sizeof(struct qic_u64) &&
               offsetof(qemu_plugin_u64, score) == offsetof(struct qic_u64, score) &&
               offsetof(qemu_plugin_u64, offset) == offsetof(struct qic_u64, offset),
               "the layout of qemu_plugin_u64");
_Static_assert(QEMU_PLUGIN_INLINE_ADD_U64 == 0, "the inline add operation");
#endif

typedef uint64_t qemu_plugin_id_t;
typedef void (*qemu_plugin_udata_cb_t)(void *userdata);
typedef void (*qemu_plugin_vcpu_tb_trans_cb_t)(struct qemu_plugin_tb *tb, void *userdata);

void qemu_plugin_register_vcpu_tb_trans_cb(qemu_plugin_id_t id,
                                           qemu_plugin_vcpu_tb_trans_cb_t cb,
                                           void *userdata);
void qemu_plugin_register_vcpu_insn_exec_inline_per_vcpu(struct qemu_plugin_insn *insn,
                                                         enum qemu_plugin_op op,
                                                         qemu_plugin_u64 entry,
                                                         uint64_t imm);
size_t qemu_plugin_tb_n_insns(const struct qemu_plugin_tb *tb);
struct qemu_plugin_insn *qemu_plugin_tb_get_insn(const struct qemu_plugin_tb *tb,
                                                 size_t idx);
void qemu_plugin_register_atexit_cb(qemu_plugin_id_t id, qemu_plugin_udata_cb_t cb,
                                    void *userdata);
void qemu_plugin_outs(const char *string);
struct qemu_plugin_scoreboard *qemu_plugin_scoreboard_new(size_t element_size);
void qemu_plugin_scoreboard_free(struct qemu_plugin_scoreboard *score);
uint64_t qemu_plugin_u64_sum(qemu_plugin_u64 entry);
QIC_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info,
                                   int argc, char **argv);
extern QIC_EXPORT int qemu_plugin_version;

QIC_EXPORT int qemu_plugin_version = QIC_API_VERSION;

static struct qemu_plugin_scoreboard *counts;
static qemu_plugin_u64 count;

/* A block was translated: every instruction of it adds 1 when it executes. */
static void translated(struct qemu_plugin_tb *tb, void *userdata)
{
    size_t n = qemu_plugin_tb_n_insns(tb), k;

    (void)userdata;
    for (k = 0; k < n; k++)
        qemu_plugin_register_vcpu_insn_exec_inline_per_vcpu(qemu_plugin_tb_get_insn(tb, k),
                                                             QEMU_PLUGIN_INLINE_ADD_U64,
                                                             count, 1);
}

/* "insns: N\n" for the sum of the per-vCPU counters. */
static void finished(void *userdata)
{
    static const char prefix[] = "insns: ";
    char line[sizeof prefix + 21];
    char digits[20];
    uint64_t total = qemu_plugin_u64_sum(count);
    size_t n = 0, k;

    (void)userdata;
    do {
        digits[n++] = (char)('0' + total % 10);
        total /= 10;
    } while (total != 0);
    for (k = 0; prefix[k] != '\0'; k++)
        line[k] = prefix[k];
    while (n > 0)
        line[k++] = digits[--n];
    line[k++] = '\n';
    line[k] = '\0';
    qemu_plugin_outs(line);
    qemu_plugin_scoreboard_free(counts);
    counts = NULL;
}

QIC_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info,
                                   int argc, char **argv)
{
    (void)info;
    (void)argv;
    if (argc != 0) {
        qemu_plugin_outs("qemu-insn-count: the plugin takes no arguments\n");
        return 1;
    }
    counts = qemu_plugin_scoreboard_new(sizeof(uint64_t));
    if (counts == NULL)
        return 1;
    count.score = counts;
    count.offset = 0;
    qemu_plugin_register_vcpu_tb_trans_cb(id, translated, NULL);
    qemu_plugin_register_atexit_cb(id, finished, NULL);
    return 0;
}
