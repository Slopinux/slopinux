//! Evaluate the actual script program without installing a filter on the host.
#[path = "../../spam/src/sandbox_filter.rs"]
mod policy;

fn action(arch: u32, nr: u32, flags: u32) -> u32 {
    let code = policy::script_filter();
    let mut a = 0;
    let mut pc = 0;
    while let Some(i) = code.get(pc) {
        pc += 1;
        let take = match i.code {
            0x20 => {
                a = match i.k {
                    0 => nr,
                    4 => arch,
                    16 => flags,
                    _ => return 0,
                };
                continue;
            }
            0x15 => a == i.k,
            0x35 => a >= i.k,
            0x45 => a & i.k != 0,
            6 => return i.k,
            _ => return 0,
        };
        pc += usize::from(if take { i.yes } else { i.no });
    }
    0
}

pub fn run(mut check: impl FnMut(bool, &str)) {
    const NATIVE: u32 = 0xc000003e;
    const DENY: u32 = 0x50001;
    const ALLOW: u32 = 0x7fff0000;
    check(action(0x40000003, 20, 0) == DENY, "i386 getpid");
    check(action(NATIVE, 0x40000027, 0) == DENY, "x32 getpid");
    check(action(NATIVE, 435, 0) == 0x50026, "clone3 fallback");
    for bit in [17, 25, 26, 27, 28, 29, 30] {
        check(action(NATIVE, 56, 17 | (1 << bit)) == DENY, "namespace clone");
    }
    for nr in [39, 56, 57, 59] {
        check(action(NATIVE, nr, 17) == ALLOW, "native getpid/clone/fork/execve");
    }
    for nr in [
        101, 155, 161, 165, 166, 248, 249, 250, 272, 298, 308, 310, 311, 321, 323,
        425, 426, 427, 428, 429, 430, 431, 432, 433, 438, 442,
    ] {
        check(action(NATIVE, nr, 0) == DENY, "blocked native syscall");
    }
    check(action(NATIVE, 467, 0) == DENY, "open_tree_attr");
    check(action(NATIVE, 472, 0) == DENY, "fchroot");
}
