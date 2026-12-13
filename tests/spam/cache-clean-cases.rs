//! Stage 8 #12 part 7 (D-138): which cache entries `spam cache clean` accepts.
//! Only the files spam writes into `STATE/cache` are removed; anything else
//! refuses the whole command. The host suite (spam-cache-clean-test.py) covers
//! the same rules on real files.
use super::Checks;
use alloc::format;
use sloplibc::ffi;
use spam::{
    cache_clean::{classify, Kind},
    fs::Policy,
};

const ARCHIVE: &str = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.slpkg";
const LEFTOVER: &str = ".tmp-0123456789abcdef0123456789abcdef";

pub fn run(c: &mut Checks) {
    let file = ffi::S_IFREG;
    for policy in [Policy::Private, Policy::Shared] {
        let owner = policy.owner();
        let mode = policy.file_mode();
        let accepted = |name: &str, m: u32, links: u64, uid: u32| classify(name, m, links, uid, policy);
        c.check(accepted(ARCHIVE, file | mode, 1, owner) == Ok(Kind::Archive), "a cached archive");
        c.check(accepted(LEFTOVER, file | mode, 1, owner) == Ok(Kind::Interrupted), "an interrupted write");
        // A kill between creating a .tmp- file and setting its mode leaves 0600.
        c.check(
            accepted(LEFTOVER, file | 0o600, 1, owner) == Ok(Kind::Interrupted),
            "an interrupted write with its creation mode",
        );
        for name in [
            "0123456789ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef.slpkg",
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcde.slpkg",
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef0.slpkg",
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdeg.slpkg",
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
            "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef.slpkg.tmp",
            ".tmp-0123456789abcdef0123456789abcde",
            ".tmp-0123456789abcdef0123456789abcdef0",
            ".tmp-0123456789abcdef0123456789abcdeg",
            ".tmp-",
            "list.json",
            "s-0123456789abcdef0123456789abcdef.json",
            "store",
            "notes.txt",
            ".slpkg",
        ] {
            c.check(accepted(name, file | mode, 1, owner).is_err(), &format!("refused name {}", name));
        }
        for (what, kind) in [
            ("a symbolic link", ffi::S_IFLNK),
            ("a directory", ffi::S_IFDIR),
            ("a FIFO", 0o010000),
            ("a character device", 0o020000),
            ("a block device", 0o060000),
            ("a socket", 0o140000),
        ] {
            for name in [ARCHIVE, LEFTOVER] {
                c.check(
                    accepted(name, kind | mode, 1, owner).is_err(),
                    &format!("{} named {} is refused", what, name),
                );
            }
        }
        for name in [ARCHIVE, LEFTOVER] {
            c.check(accepted(name, file | mode, 2, owner).is_err(), "a hard link is refused");
            c.check(accepted(name, file | mode, 0, owner).is_err(), "an unlinked count is refused");
            c.check(
                accepted(name, file | mode, 1, owner.wrapping_add(1)).is_err(),
                "another owner is refused",
            );
        }
        for other in [0o600, 0o644, 0o640, 0o666, 0o4644, 0o755, 0o000] {
            if other == mode {
                continue;
            }
            c.check(
                accepted(ARCHIVE, file | other, 1, owner).is_err(),
                &format!("an archive of mode {:o} is refused", other),
            );
        }
    }
    c.check(Kind::Archive.action() == "remove-cached-archive", "archive action");
    c.check(Kind::Interrupted.action() == "remove-interrupted-write", "interrupted action");
}
