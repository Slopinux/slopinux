//! Filesystem tests (D-019): mkdir/rmdir, chdir and getcwd, rename and hard links,
//! umask and chmod, chown, access, symlinks, utimensat, statfs, mknod (device nodes
//! only in QEMU as root), directory reading, uname, the kernel log and sync.

use sloplibc::fd::{self, AT_FDCWD, O_CLOEXEC, O_CREAT, O_EXCL, O_TRUNC, O_WRONLY};
use sloplibc::fs::{self, ReadDir, F_OK, R_OK, W_OK, X_OK};
use sloplibc::time::Timespec;
use sloplibc::{process, sys, Errno};

use crate::harness::{self, expect, is_err};

const FS_DIR: &[u8] = b"slop-fs-dir";
const FS_DIR_A: &[u8] = b"slop-fs-dir/a";
const FS_DIR_RENAMED: &[u8] = b"slop-fs-dir/renamed";
const FS_DIR_HARD: &[u8] = b"slop-fs-dir/hard";
const FS_DIR_BADLINK: &[u8] = b"slop-fs-dir/badlink";
const FS_FILE: &[u8] = b"slop-fs-file";
const FS_FILE_CHILD: &[u8] = b"slop-fs-file/x";
const FS_LINK: &[u8] = b"slop-fs-link";
const FS_NODE: &[u8] = b"slop-fs-node";
const FS_MISSING: &[u8] = b"slop-fs-missing";

fn remove_tree() {
    let _ = fs::unlink(FS_DIR_A);
    let _ = fs::unlink(FS_LINK);
    let _ = fs::unlink(FS_NODE);
    let _ = fs::unlink(FS_FILE);
    let _ = fs::rmdir(FS_DIR);
}

/// Creates an empty file; returns whether every step worked.
fn create_file(path: &[u8], flags: i32, mode: u32) -> bool {
    match fd::open(path, O_WRONLY | O_CREAT | O_CLOEXEC | flags, mode) {
        Ok(fd) => fd::close(fd).is_ok(),
        Err(_) => false,
    }
}

fn contains(haystack: &[u8], needle: &[u8]) -> bool {
    haystack.windows(needle.len()).any(|window| window == needle)
}

fn test_mkdir_chdir() {
    remove_tree();
    expect(fs::mkdir(FS_DIR, 0o700).is_ok(), "mkdir creates a directory");
    let st = fs::stat(FS_DIR);
    expect(st.is_ok(), "stat sees the new directory");
    expect(st.is_ok_and(|st| st.is_dir()), "the new entry is a directory");
    expect(st.is_ok_and(|st| st.st_mode & 0o777 == 0o700), "mkdir applies the requested mode");

    expect(
        is_err(fs::mkdir(FS_DIR, 0o700), Errno::EEXIST),
        "mkdir of an existing directory fails with EEXIST",
    );

    expect(fs::chdir(FS_DIR).is_ok(), "chdir enters the directory");
    let fd = fd::open(b"a", O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0o600);
    expect(fd.is_ok(), "a relative file can be created after chdir");
    if let Ok(fd) = fd {
        expect(fd::write(fd, b"x") == Ok(1), "write to the relative file");
        expect(fd::close(fd).is_ok(), "close the relative file");
    }
    expect(fs::chdir(b"..").is_ok(), "chdir leaves the directory");
    let st = fs::stat(FS_DIR_A);
    expect(st.is_ok(), "the file is visible from the parent");
    expect(st.is_ok_and(|st| st.is_file()), "the relative file is regular");

    expect(
        is_err(fs::rmdir(FS_DIR), Errno::ENOTEMPTY),
        "rmdir of a non-empty directory fails with ENOTEMPTY",
    );
    expect(fs::unlink(FS_DIR_A).is_ok(), "unlink removes the file");
    expect(fs::rmdir(FS_DIR).is_ok(), "rmdir removes the empty directory");

    expect(
        is_err(fs::chdir(FS_MISSING), Errno::ENOENT),
        "chdir to a missing directory fails with ENOENT",
    );
    expect(
        is_err(fs::rmdir(FS_MISSING), Errno::ENOENT),
        "rmdir of a missing directory fails with ENOENT",
    );
}

fn test_statfs() {
    let root = fs::statfs(b".");
    expect(root.is_ok(), "statfs succeeds on the current directory");
    let Ok(root) = root else {
        return;
    };
    expect(root.f_bsize > 0, "statfs reports a positive block size");
    expect(root.f_blocks > 0, "statfs reports a non-zero block count");
    expect(root.f_namelen > 0, "statfs reports a positive name limit");
    expect(root.f_bfree <= root.f_blocks, "statfs reports no more free blocks than blocks");

    let _ = fs::unlink(FS_FILE);
    let fd = fd::open(FS_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0o600);
    expect(fd.is_ok(), "statfs: create a file");
    if let Ok(fd) = fd {
        let file = fs::fstatfs(fd);
        expect(file.is_ok(), "fstatfs succeeds on an open file");
        expect(
            file.is_ok_and(|file| file.f_bsize == root.f_bsize && file.f_type == root.f_type),
            "fstatfs reports the same block size and type as statfs",
        );
        expect(fd::close(fd).is_ok(), "statfs: close the file");
        expect(is_err(fs::fstatfs(fd), Errno::EBADF), "fstatfs of a closed fd fails with EBADF");
    }
    expect(
        is_err(fs::statfs(FS_MISSING), Errno::ENOENT),
        "statfs of a missing path fails with ENOENT",
    );
    expect(fs::unlink(FS_FILE).is_ok(), "statfs: remove the file");
}

fn test_klog() {
    let invalid = sys::klogctl(99, None, 0);
    expect(
        is_err(invalid, Errno::EINVAL) || is_err(invalid, Errno::EPERM),
        "klogctl rejects an invalid action with EINVAL or EPERM",
    );

    let size = sys::klogctl(sys::KLOG_ACTION_SIZE_BUFFER, None, 0);
    expect(
        size.is_ok() || is_err(size, Errno::EPERM),
        "klogctl size query succeeds or needs CAP_SYSLOG",
    );
    if size.is_ok() {
        // Allowed to read the log (root, or dmesg_restrict off): the kernel has
        // logged something by now, and never more than the buffer holds.
        let mut buf = [0u8; 256];
        let got = sys::klogctl(sys::KLOG_ACTION_READ_ALL, Some(&mut buf), 0);
        expect(
            got.is_ok_and(|n| n > 0 && n <= 256) || is_err(got, Errno::EPERM),
            "klogctl reads the log into a buffer",
        );
    }
}

fn test_umask() {
    let _ = fs::unlink(FS_FILE);
    let old = fs::umask(0o077);
    expect(create_file(FS_FILE, O_EXCL, 0o666), "open creates a file under umask 077");
    expect(fs::umask(old) == 0o077, "umask returns the previous mask");

    expect(
        fs::stat(FS_FILE).is_ok_and(|st| st.st_mode & 0o777 == 0o600),
        "umask 077 removes group and other bits",
    );
    expect(fs::chmod(FS_FILE, 0o640).is_ok(), "chmod changes the mode");
    expect(
        fs::stat(FS_FILE).is_ok_and(|st| st.st_mode & 0o777 == 0o640),
        "chmod stored the new mode",
    );
    expect(
        is_err(fs::chmod(FS_MISSING, 0o640), Errno::ENOENT),
        "chmod of a missing file fails with ENOENT",
    );
    expect(fs::unlink(FS_FILE).is_ok(), "unlink the umask file");
}

fn test_symlinks() {
    let mut buf = [b'z'; 16];

    let _ = fs::unlink(FS_FILE);
    let _ = fs::unlink(FS_LINK);
    expect(create_file(FS_FILE, O_EXCL, 0o600), "create the symlink target");

    expect(fs::symlink(FS_FILE, FS_LINK).is_ok(), "symlink creates a link");
    expect(
        is_err(fs::symlink(FS_FILE, FS_LINK), Errno::EEXIST),
        "symlink to an existing name fails with EEXIST",
    );

    expect(fs::lstat(FS_LINK).is_ok_and(|st| st.is_symlink()), "lstat reports a symlink");
    expect(
        fs::lstat(FS_LINK).is_ok_and(|st| st.st_size == FS_FILE.len() as i64),
        "lstat reports the length of the link's target",
    );
    expect(
        fs::stat(FS_LINK).is_ok_and(|st| st.is_file()),
        "stat of the link reports the target type",
    );

    let len = fs::readlink(FS_LINK, &mut buf);
    expect(len == Ok(FS_FILE.len()), "readlink returns the target length");
    if let Ok(len) = len {
        expect(&buf[..len] == FS_FILE, "readlink returns the target");
        expect(buf[len] == b'z', "readlink does not add a NUL");
    }

    buf = [b'z'; 16];
    expect(fs::readlink(FS_LINK, &mut buf[..2]) == Ok(2), "a short readlink buffer truncates");
    expect(buf[..2] == FS_FILE[..2], "the truncated bytes are the target prefix");
    expect(buf[2] == b'z', "truncated readlink writes only the returned bytes");

    expect(
        is_err(fs::readlink(FS_LINK, &mut []), Errno::EINVAL),
        "readlink with size 0 fails with EINVAL",
    );
    expect(
        is_err(fs::readlink(FS_MISSING, &mut buf), Errno::ENOENT),
        "readlink of a missing path fails with ENOENT",
    );
    expect(
        is_err(fs::readlink(FS_FILE, &mut buf), Errno::EINVAL),
        "readlink of a regular file fails with EINVAL",
    );

    expect(fs::unlink(FS_LINK).is_ok(), "unlink removes the symlink");
    expect(fs::unlink(FS_FILE).is_ok(), "unlink removes the target");
}

fn test_mknod() {
    let _ = fs::unlink(FS_NODE);
    // The kernel reads the device number as 32 bits; a larger one must be refused,
    // not cut down to another device (here 4096:0 would become 0:0).
    expect(
        is_err(fs::mknod(FS_NODE, fs::S_IFCHR | 0o600, fs::makedev(4096, 0)), Errno::EINVAL),
        "mknod of a device number beyond 32 bits fails with EINVAL",
    );
    expect(is_err(fs::lstat(FS_NODE), Errno::ENOENT), "the refused mknod created nothing");

    // A FIFO needs no privilege.
    expect(fs::mknod(FS_NODE, fs::S_IFIFO | 0o600, 0).is_ok(), "mknod creates a FIFO");
    expect(
        fs::lstat(FS_NODE).is_ok_and(|st| st.is_fifo() && st.st_mode & 0o777 == 0o600),
        "mknod created a FIFO with the requested mode",
    );
    expect(
        is_err(fs::mknod(FS_NODE, fs::S_IFIFO | 0o600, 0), Errno::EEXIST),
        "mknod of an existing name fails with EEXIST",
    );
    expect(fs::unlink(FS_NODE).is_ok(), "unlink removes the FIFO");

    // A device node needs CAP_MKNOD; the host run is unprivileged.
    if !harness::is_init() {
        if process::getuid() != 0 {
            expect(
                is_err(fs::mknod(FS_NODE, fs::S_IFCHR | 0o600, fs::makedev(1, 3)), Errno::EPERM),
                "mknod of a device without privilege fails with EPERM",
            );
        }
        return;
    }

    // The largest device number the kernel can store round-trips.
    let widest = fs::makedev(0xfff, 0xf_ffff);
    expect(widest == 0xffff_ffff, "makedev of the widest 32-bit device number");
    expect(
        fs::mknod(FS_NODE, fs::S_IFBLK | 0o600, widest).is_ok()
            && fs::lstat(FS_NODE).is_ok_and(|st| {
                st.is_block_device()
                    && fs::dev_major(st.st_rdev) == 0xfff
                    && fs::dev_minor(st.st_rdev) == 0xf_ffff
            }),
        "mknod stores the widest device number",
    );
    let _ = fs::unlink(FS_NODE);
    expect(
        fs::mknod(FS_NODE, fs::S_IFCHR | 0o600, fs::makedev(1, 3)).is_ok(),
        "mknod creates a character device",
    );
    let st = fs::lstat(FS_NODE);
    expect(st.is_ok(), "lstat sees the device node");
    expect(st.is_ok_and(|st| st.is_char_device()), "mknod created a character device");
    expect(
        st.is_ok_and(|st| st.st_rdev == fs::makedev(1, 3)),
        "mknod stores the device number",
    );
    expect(fs::unlink(FS_NODE).is_ok(), "unlink removes the device node");
}

fn test_directory_listing() {
    let mut saw_a = false;
    let mut saw_dot = false;
    let mut saw_dotdot = false;
    let mut count = 0;

    remove_tree();
    expect(fs::mkdir(FS_DIR, 0o700).is_ok(), "ReadDir: create the directory");
    expect(create_file(FS_DIR_A, O_EXCL, 0o600), "ReadDir: create a child file");

    let dir = ReadDir::open(FS_DIR);
    expect(dir.is_ok(), "ReadDir opens the directory");
    if let Ok(mut dir) = dir {
        expect(
            fd::fcntl(dir.fd(), fd::F_GETFD, 0) == Ok(fd::FD_CLOEXEC),
            "ReadDir opens its descriptor close-on-exec",
        );
        loop {
            match dir.next_entry() {
                Ok(Some(entry)) => {
                    count += 1;
                    if entry.name == b"a" {
                        saw_a = true;
                        expect(
                            entry.file_type == fs::DT_REG || entry.file_type == fs::DT_UNKNOWN,
                            "ReadDir reports the child type or DT_UNKNOWN",
                        );
                        expect(
                            fs::stat(FS_DIR_A).is_ok_and(|st| st.st_ino == entry.ino),
                            "ReadDir reports the child's inode number",
                        );
                    }
                    if entry.name == b"." {
                        saw_dot = true;
                        expect(
                            entry.file_type == fs::DT_DIR || entry.file_type == fs::DT_UNKNOWN,
                            "ReadDir reports . as a directory or DT_UNKNOWN",
                        );
                    }
                    if entry.name == b".." {
                        saw_dotdot = true;
                    }
                }
                Ok(None) => break,
                Err(_) => {
                    expect(false, "ReadDir reads every entry");
                    break;
                }
            }
        }
        expect(matches!(dir.next_entry(), Ok(None)), "ReadDir stays at the end");
        let dir_fd = dir.fd();
        expect(dir.close().is_ok(), "ReadDir closes the directory");
        expect(is_err(fd::close(dir_fd), Errno::EBADF), "ReadDir::close closed the descriptor");
    }
    expect(saw_a, "ReadDir lists the child");
    expect(saw_dot, "ReadDir lists .");
    expect(saw_dotdot, "ReadDir lists ..");
    expect(count == 3, "ReadDir lists nothing else");

    expect(
        ReadDir::open(FS_MISSING).is_err_and(|error| error == Errno::ENOENT),
        "ReadDir of a missing directory fails with ENOENT",
    );
    expect(
        ReadDir::open(FS_DIR_A).is_err_and(|error| error == Errno::ENOTDIR),
        "ReadDir of a regular file fails with ENOTDIR",
    );

    // Dropping a reader closes its descriptor: the lowest free number is reused.
    if let Ok(dir) = ReadDir::open(FS_DIR) {
        let dir_fd = dir.fd();
        drop(dir);
        expect(is_err(fd::close(dir_fd), Errno::EBADF), "dropping a ReadDir closes the descriptor");
    }

    expect(fs::unlink(FS_DIR_A).is_ok(), "ReadDir: remove the child");
    expect(fs::rmdir(FS_DIR).is_ok(), "ReadDir: remove the directory");
}

/// The path of the `i`-th file of the large directory test.
fn long_name(i: usize) -> [u8; 31] {
    let mut name = *b"slop-fs-dir/long-entry-name-000";
    name[28] = b'0' + (i / 100) as u8;
    name[29] = b'0' + (i / 10 % 10) as u8;
    name[30] = b'0' + (i % 10) as u8;
    name
}

/// More entries than one getdents64 buffer holds: every name must come back exactly
/// once across the refills.
fn test_large_directory() {
    const ENTRIES: usize = 300;
    let mut seen = [false; ENTRIES];
    let mut ok = true;
    let mut extra = 0;

    let _ = fs::rmdir(FS_DIR);
    expect(fs::mkdir(FS_DIR, 0o700).is_ok(), "large directory: create the directory");
    for i in 0..ENTRIES {
        ok &= create_file(&long_name(i), O_EXCL, 0o600);
    }
    expect(ok, "large directory: create 300 files");

    if let Ok(mut dir) = ReadDir::open(FS_DIR) {
        loop {
            match dir.next_entry() {
                Ok(Some(entry)) => {
                    let full = long_name(0);
                    let prefix = &full[FS_DIR.len() + 1..28];
                    let digits = entry.name.strip_prefix(prefix).filter(|d| d.len() == 3);
                    match digits {
                        Some(d) if d.iter().all(u8::is_ascii_digit) => {
                            let i = usize::from(d[0] - b'0') * 100
                                + usize::from(d[1] - b'0') * 10
                                + usize::from(d[2] - b'0');
                            if i < ENTRIES && !seen[i] {
                                seen[i] = true;
                            } else {
                                ok = false;
                            }
                        }
                        _ if entry.name == b"." || entry.name == b".." => {}
                        _ => extra += 1,
                    }
                }
                Ok(None) => break,
                Err(_) => {
                    ok = false;
                    break;
                }
            }
        }
    } else {
        ok = false;
    }
    expect(ok && seen.iter().all(|&s| s), "ReadDir returns each of 300 entries exactly once");
    expect(extra == 0, "ReadDir returns no unknown entries");

    ok = true;
    for i in 0..ENTRIES {
        ok &= fs::unlink(&long_name(i)).is_ok();
    }
    expect(ok, "large directory: remove the files");
    expect(fs::rmdir(FS_DIR).is_ok(), "large directory: remove the directory");
}

fn test_getcwd() {
    let mut buf = [0u8; 256];
    let mut small = [0u8; 2];

    let _ = fs::rmdir(FS_DIR);
    expect(fs::mkdir(FS_DIR, 0o700).is_ok(), "getcwd: create the directory");
    expect(fs::chdir(FS_DIR).is_ok(), "getcwd: enter the directory");
    let cwd = fs::getcwd(&mut buf);
    expect(cwd.is_ok(), "getcwd returns the directory");
    if let Ok(cwd) = cwd {
        expect(cwd.first() == Some(&b'/'), "getcwd returns an absolute path");
        expect(cwd.ends_with(FS_DIR) && contains(cwd, FS_DIR), "getcwd ends with the directory name");
        expect(!cwd.contains(&0), "getcwd returns the path without its terminator");
        let len = cwd.len();
        expect(buf[len] == 0, "getcwd leaves the terminator in the buffer");
        // A buffer with room for the path but not for its terminator is too small.
        let mut exact = [0u8; 256];
        expect(
            is_err(fs::getcwd(&mut exact[..len]).map(|_| ()), Errno::ERANGE),
            "getcwd without room for the terminator fails with ERANGE",
        );
        expect(
            fs::getcwd(&mut exact[..len + 1]).is_ok_and(|again| again.len() == len),
            "getcwd with exactly enough room succeeds",
        );
    }
    expect(
        is_err(fs::getcwd(&mut small).map(|_| ()), Errno::ERANGE),
        "getcwd with a short buffer fails with ERANGE",
    );
    expect(fs::chdir(b"..").is_ok(), "getcwd: return to the parent");
    expect(fs::rmdir(FS_DIR).is_ok(), "getcwd: remove the directory");
}

fn test_rename_link() {
    let _ = fs::unlink(FS_FILE);
    let _ = fs::unlink(FS_DIR_RENAMED);
    let _ = fs::unlink(FS_DIR_HARD);
    let made = fs::mkdir(FS_DIR, 0o755);
    expect(made.is_ok() || is_err(made, Errno::EEXIST), "rename: make the directory");
    let fd = fd::open(FS_FILE, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0o600);
    expect(fd.is_ok(), "rename: create the source file");
    if let Ok(fd) = fd {
        expect(fd::write(fd, b"x") == Ok(1), "rename: write the source file");
        expect(fd::close(fd).is_ok(), "rename: close the source file");
    }
    expect(fs::rename(FS_FILE, FS_DIR_RENAMED).is_ok(), "rename moves a file");
    expect(
        is_err(fs::stat(FS_FILE), Errno::ENOENT),
        "the old name is gone after rename (ENOENT)",
    );
    expect(fs::stat(FS_DIR_RENAMED).is_ok(), "the new name exists after rename");
    expect(
        is_err(fs::rename(FS_MISSING, FS_FILE), Errno::ENOENT),
        "rename of a missing file fails with ENOENT",
    );

    expect(fs::link(FS_DIR_RENAMED, FS_DIR_HARD).is_ok(), "link creates a hard link");
    expect(
        fs::stat(FS_DIR_HARD).is_ok_and(|st| st.st_nlink == 2),
        "the hard link raises the link count",
    );
    expect(
        is_err(fs::link(FS_MISSING, FS_DIR_BADLINK), Errno::ENOENT),
        "link of a missing file fails with ENOENT",
    );
    expect(
        is_err(fs::link(FS_DIR_RENAMED, FS_DIR_HARD), Errno::EEXIST),
        "link to an existing name fails with EEXIST",
    );
    expect(fs::unlink(FS_DIR_HARD).is_ok(), "unlink removes the hard link");
    expect(fs::unlink(FS_DIR_RENAMED).is_ok(), "unlink removes the renamed file");
    expect(fs::rmdir(FS_DIR).is_ok(), "rename: remove the directory");
}

fn test_uname_and_ids() {
    let uid = process::getuid();
    let gid = process::getgid();

    expect(uid != u32::MAX, "getuid returns an id");
    expect(gid != u32::MAX, "getgid returns an id");
    if harness::is_init() {
        expect(uid == 0 && gid == 0, "PID 1 runs as root");
    }
    let uts = sys::uname();
    expect(uts.is_ok(), "uname succeeds");
    if let Ok(uts) = uts {
        expect(uts.sysname() == b"Linux", "uname reports Linux");
        expect(uts.machine() == b"x86_64", "uname reports the machine");
        expect(
            uts.release().first().is_some_and(u8::is_ascii_digit),
            "uname reports a release that starts with a digit",
        );
        expect(!uts.version().is_empty(), "uname reports a version");
        expect(
            !uts.nodename().contains(&0) && !uts.domainname().contains(&0),
            "uname fields end at their terminator",
        );
    }

    let _ = fs::unlink(FS_FILE);
    expect(create_file(FS_FILE, O_TRUNC, 0o600), "chown: create a file");
    expect(fs::chown(FS_FILE, uid, gid).is_ok(), "chown accepts the current ids");
    expect(
        fs::stat(FS_FILE).is_ok_and(|st| st.st_uid == uid && st.st_gid == gid),
        "chown keeps the current owner",
    );
    expect(
        is_err(fs::chown(FS_MISSING, uid, gid), Errno::ENOENT),
        "chown of a missing file fails with ENOENT",
    );
    expect(fs::unlink(FS_FILE).is_ok(), "chown: remove the file");
}

fn test_utimensat() {
    let times = [Timespec { tv_sec: 1000, tv_nsec: 0 }, Timespec { tv_sec: 2000, tv_nsec: 500 }];

    let _ = fs::unlink(FS_FILE);
    expect(create_file(FS_FILE, O_TRUNC, 0o600), "utimensat: create a file");
    expect(
        fs::utimensat(AT_FDCWD, FS_FILE, Some(&times), 0).is_ok(),
        "utimensat sets explicit times",
    );
    let st = fs::stat(FS_FILE);
    expect(st.is_ok(), "utimensat: stat the file");
    expect(
        st.is_ok_and(|st| st.st_atim.tv_sec == 1000 && st.st_mtim.tv_sec == 2000),
        "utimensat stored the requested times",
    );
    expect(
        st.is_ok_and(|st| st.st_atim.tv_nsec == 0 && st.st_mtim.tv_nsec == 500),
        "utimensat stored the nanoseconds",
    );

    // UTIME_OMIT leaves one time alone while the other is set.
    let partial = [
        Timespec { tv_sec: 0, tv_nsec: fs::UTIME_OMIT },
        Timespec { tv_sec: 3000, tv_nsec: 0 },
    ];
    expect(
        fs::utimensat(AT_FDCWD, FS_FILE, Some(&partial), 0).is_ok(),
        "utimensat with UTIME_OMIT",
    );
    expect(
        fs::stat(FS_FILE).is_ok_and(|st| st.st_atim.tv_sec == 1000 && st.st_mtim.tv_sec == 3000),
        "UTIME_OMIT keeps the access time",
    );

    expect(
        fs::utimensat(AT_FDCWD, FS_FILE, None, 0).is_ok(),
        "utimensat without times updates to now",
    );
    expect(
        fs::stat(FS_FILE).is_ok_and(|st| st.st_mtim.tv_sec > 3000),
        "utimensat without times stored the current time",
    );
    expect(
        is_err(fs::utimensat(AT_FDCWD, FS_MISSING, None, 0), Errno::ENOENT),
        "utimensat of a missing file fails with ENOENT",
    );
    expect(fs::unlink(FS_FILE).is_ok(), "utimensat: remove the file");
}

/// Permission results depend on the caller: root passes read/write checks on mode 0.
fn test_access() {
    let _ = fs::unlink(FS_FILE);
    expect(create_file(FS_FILE, O_EXCL, 0o600), "access: create a file");
    expect(fs::access(FS_FILE, F_OK).is_ok(), "access F_OK finds an existing file");
    expect(fs::access(FS_FILE, R_OK | W_OK).is_ok(), "access R_OK|W_OK on a 0600 file");
    expect(
        is_err(fs::access(FS_FILE, X_OK), Errno::EACCES),
        "access X_OK on a 0600 file fails with EACCES",
    );
    expect(fs::chmod(FS_FILE, 0o700).is_ok(), "access: chmod 0700");
    expect(fs::access(FS_FILE, X_OK).is_ok(), "access X_OK on a 0700 file");
    expect(fs::chmod(FS_FILE, 0).is_ok(), "access: chmod 0");
    if process::getuid() != 0 {
        expect(
            is_err(fs::access(FS_FILE, R_OK), Errno::EACCES),
            "access R_OK on a mode 0 file fails with EACCES",
        );
    } else {
        expect(fs::access(FS_FILE, R_OK | W_OK).is_ok(), "access: root reads a mode 0 file");
    }
    expect(
        is_err(fs::access(FS_MISSING, F_OK), Errno::ENOENT),
        "access of a missing file fails with ENOENT",
    );
    expect(
        is_err(fs::access(FS_FILE_CHILD, F_OK), Errno::ENOTDIR),
        "access through a regular file fails with ENOTDIR",
    );
    expect(
        is_err(fs::access(FS_FILE, 8), Errno::EINVAL),
        "access with an invalid mode fails with EINVAL",
    );
    expect(fs::unlink(FS_FILE).is_ok(), "access: remove the file");
}

/// Mounting changes the system, so a tmpfs is really mounted and unmounted only as
/// PID 1 in QEMU (AGENTS.md §7). On the host only sloplibc's argument checks and the
/// kernel's refusal of an unprivileged caller are tested.
fn test_mount() {
    let _ = fs::rmdir(FS_DIR);
    expect(fs::mkdir(FS_DIR, 0o700).is_ok(), "mount: create the mount point");
    expect(
        is_err(fs::mount(b"none", b"slop\0dir", b"tmpfs", 0, None), Errno::EINVAL),
        "mount of a target with a NUL byte fails with EINVAL",
    );
    expect(
        is_err(fs::mount(b"none", FS_DIR, b"tmpfs", 0, Some(b"size=1m\0")), Errno::EINVAL),
        "mount with a NUL byte in its data fails with EINVAL",
    );

    if !harness::is_init() {
        if process::getuid() == 0 {
            expect(fs::rmdir(FS_DIR).is_ok(), "mount: remove the mount point");
            return;
        }
        expect(
            is_err(fs::mount(b"none", FS_DIR, b"tmpfs", 0, None), Errno::EPERM),
            "mount without privilege fails with EPERM",
        );
        expect(
            is_err(fs::umount2(FS_DIR, 0), Errno::EPERM),
            "umount2 without privilege fails with EPERM",
        );
    } else {
        expect(
            is_err(fs::mount(b"none", FS_DIR, b"slop-no-such-fs", 0, None), Errno::ENODEV),
            "mount of an unknown filesystem type fails with ENODEV",
        );
        expect(
            is_err(fs::umount2(FS_DIR, 0), Errno::EINVAL),
            "umount2 of a directory that is not a mount point fails with EINVAL",
        );
        let flags = fs::MS_NOSUID | fs::MS_NODEV;
        let mounted = fs::mount(b"none", FS_DIR, b"tmpfs", flags, Some(b"size=64k,mode=0750"));
        expect(mounted.is_ok(), "mount a tmpfs with flags and a data string");
        if mounted.is_ok() {
            // TMPFS_MAGIC from statfs(2); the data string set the root's mode.
            expect(
                fs::statfs(FS_DIR).is_ok_and(|st| st.f_type == 0x0102_1994),
                "statfs sees the mounted tmpfs",
            );
            expect(
                fs::stat(FS_DIR).is_ok_and(|st| st.st_mode & 0o777 == 0o750),
                "the mount data string reached the filesystem",
            );
            expect(create_file(FS_DIR_A, O_EXCL, 0o600), "create a file on the mounted tmpfs");
            expect(fs::umount2(FS_DIR, fs::MNT_DETACH).is_ok(), "umount2 detaches the tmpfs");
            expect(
                is_err(fs::stat(FS_DIR_A), Errno::ENOENT),
                "the file on the tmpfs is gone after umount2",
            );
        }
    }
    expect(fs::rmdir(FS_DIR).is_ok(), "mount: remove the mount point");
}

pub fn run() {
    test_access();
    test_mkdir_chdir();
    test_getcwd();
    test_rename_link();
    test_uname_and_ids();
    test_utimensat();
    test_statfs();
    test_klog();
    test_umask();
    test_symlinks();
    test_mknod();
    test_directory_listing();
    test_large_directory();
    test_mount();
    fs::sync();
}
