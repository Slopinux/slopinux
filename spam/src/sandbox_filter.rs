//! Classic BPF for the x86_64 build script (D-112).

#[repr(C)]
#[derive(Clone, Copy)]
pub(crate) struct Insn { pub code: u16, pub yes: u8, pub no: u8, pub k: u32 }
const fn op(code: u16, yes: u8, no: u8, k: u32) -> Insn {
    Insn { code, yes, no, k }
}
const DENY: Insn = op(6, 0, 0, 0x50000 | 1 /* EPERM */);
const ALLOW: Insn = op(6, 0, 0, 0x7fff0000);
const BLOCK: &[u32] = &[
    101, 310, 311, 438, // ptrace, process_vm_readv/writev, pidfd_getfd
    155, 161, 165, 166, 272, 308, // pivot_root, chroot, mount, umount2, unshare, setns
    472, // fchroot
    428, 429, 430, 431, 432, 433, 442, 467, // new mount API including open_tree_attr
    298, 321, 323, 425, 426, 427, // perf_event_open, bpf, userfaultfd, io_uring
    248, 249, 250, // add_key, request_key, keyctl
];
const HEAD: &[Insn] = &[
    op(0x20, 0, 0, 4), // LD W ABS arch
    op(0x15, 1, 0, 0xc000003e), // JEQ AUDIT_ARCH_X86_64
    DENY,
    op(0x20, 0, 0, 0), // nr
    op(0x35, 0, 1, 0x40000000), // JGE x32 bit
    DENY,
    op(0x15, 0, 1, 435), // clone3: flags behind pointer; let libc retry clone
    op(6, 0, 0, 0x50000 | 38), // ENOSYS
    op(0x15, 0, 4, 56), // clone
    op(0x20, 0, 0, 16), // low word of args[0]
    op(0x45, 0, 1, 0x7e020000), // JSET CLONE_NEW{CGROUP,UTS,IPC,USER,PID,NET,NS}
    DENY,
    ALLOW,
];

pub(crate) fn script_filter() -> [Insn; HEAD.len() + 2 * BLOCK.len() + 1] {
    let mut code = [ALLOW; HEAD.len() + 2 * BLOCK.len() + 1];
    code[..HEAD.len()].copy_from_slice(HEAD);
    for (pair, nr) in code[HEAD.len()..].as_chunks_mut::<2>().0.iter_mut().zip(BLOCK) {
        pair[0] = op(0x15, 0, 1, *nr);
        pair[1] = DENY;
    }
    code
}
