//! Tests for the file-descriptor wrappers: open, read, write, close, lseek, fcntl,
//! flock, stat, fstat, lstat and unlink.
//!
//! Files are created with relative names in the current directory: a fresh directory
//! under build/ on the host (scripts/tests/libc-test.sh), the initramfs root in QEMU.
//! The wrappers only pass the kernel's result through, so the error paths check that
//! a representative set of kernel errors comes back unchanged.

use sloplibc::cstr::PATH_MAX;
use sloplibc::fd::{
    self, Fd, FD_CLOEXEC, F_DUPFD, F_DUPFD_CLOEXEC, F_GETFD, F_GETFL, F_SETFD, F_SETFL, LOCK_EX,
    LOCK_NB, LOCK_SH, LOCK_UN, O_ACCMODE, O_APPEND, O_CLOEXEC, O_CREAT, O_DIRECTORY, O_EXCL,
    O_NONBLOCK, O_RDONLY, O_RDWR, O_TRUNC, O_WRONLY, SEEK_CUR, SEEK_END, SEEK_SET,
};
use sloplibc::{fs, Errno};

use crate::harness::{self, expect, is_err};

const FILE_A: &[u8] = b"slop-file-a";
const FILE_A_CHILD: &[u8] = b"slop-file-a/x";
const FILE_FCNTL: &[u8] = b"slop-file-fcntl";
const FILE_B: &[u8] = b"slop-file-b";
const FILE_LOCK: &[u8] = b"slop-file-lock";
const MISSING: &[u8] = b"slop-file-missing";

/// Checks that opening `path` fails with `errno`; closes the descriptor if the open
/// unexpectedly succeeds.
fn expect_open_err(path: &[u8], flags: i32, errno: Errno, what: &str) {
    let result = fd::open(path, flags, 0);
    if let Ok(fd) = result {
        let _ = fd::close(fd);
    }
    expect(is_err(result, errno), what);
}

fn test_create_write_seek() {
    let _ = fs::unlink(FILE_A); // may not exist; the result is checked below

    let fd = fd::open(FILE_A, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0o600);
    expect(fd.is_ok(), "open O_CREAT|O_EXCL creates a file");
    let Ok(fd) = fd else {
        return;
    };
    expect(fd::write(fd, b"hello") == Ok(5), "write 5 bytes to a new file");

    let again = fd::open(FILE_A, O_WRONLY | O_CREAT | O_EXCL, 0o600);
    if let Ok(extra) = again {
        let _ = fd::close(extra);
    }
    expect(is_err(again, Errno::EEXIST), "open O_EXCL of an existing file fails with EEXIST");
    {
        let mut c = [0u8; 1];

        expect(
            is_err(fd::read(fd, &mut c), Errno::EBADF),
            "read from a write-only fd fails with EBADF",
        );
    }

    expect(fd::lseek(fd, 0, SEEK_CUR) == Ok(5), "lseek SEEK_CUR reports the position");
    expect(fd::lseek(fd, 0, SEEK_END) == Ok(5), "lseek SEEK_END reports the size");
    expect(fd::lseek(fd, 10, SEEK_SET) == Ok(10), "lseek SEEK_SET past the end");
    expect(fd::write(fd, b"X") == Ok(1), "write after seeking past the end");
    expect(is_err(fd::lseek(fd, 0, 99), Errno::EINVAL), "lseek with a bad whence fails with EINVAL");
    expect(
        is_err(fd::lseek(fd, -100, SEEK_SET), Errno::EINVAL),
        "lseek to a negative offset fails with EINVAL",
    );
    expect(fd::lseek(fd, 0, SEEK_CUR) == Ok(11), "failed lseeks keep the position");

    let st = fs::fstat(fd);
    expect(st.is_ok(), "fstat of an open file");
    if let Ok(st) = st {
        expect(st.is_file(), "fstat: regular file");
        expect(!st.is_dir() && !st.is_symlink() && st.file_type() == fs::S_IFREG, "fstat: no other type");
        expect(st.st_size == 11, "fstat: size includes the hole");
        expect(st.st_nlink == 1, "fstat: one link");
        expect(st.st_mode & 0o777 == 0o600, "fstat: permissions from open");
        expect(st.st_blksize > 0, "fstat: block size");
        expect(st.st_ino != 0, "fstat: inode number");
        expect(st.st_mtim.tv_sec > 0 && (0..1_000_000_000).contains(&st.st_mtim.tv_nsec), "fstat: mtime");
    }

    expect(fd::close(fd).is_ok(), "close an open fd");
    expect(is_err(fd::close(fd), Errno::EBADF), "close an already closed fd fails with EBADF");
}

fn test_fcntl() {
    let _ = fs::unlink(FILE_FCNTL);
    let fd = fd::open(FILE_FCNTL, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0o600);
    expect(fd.is_ok(), "fcntl test: open a file");
    let Ok(fd) = fd else {
        return;
    };

    let flags = fd::fcntl(fd, F_GETFL, 0);
    expect(
        flags.is_ok_and(|flags| flags & O_ACCMODE == O_RDWR),
        "fcntl F_GETFL reports the access mode",
    );
    let flags = flags.unwrap_or(O_RDWR);
    expect(fd::fcntl(fd, F_GETFD, 0) == Ok(FD_CLOEXEC), "fcntl F_GETFD reports O_CLOEXEC");
    expect(fd::fcntl(fd, F_SETFD, 0) == Ok(0), "fcntl F_SETFD clears FD_CLOEXEC");
    expect(fd::fcntl(fd, F_GETFD, 0) == Ok(0), "fcntl F_SETFD took effect");
    expect(fd::fcntl(fd, F_SETFL, flags | O_NONBLOCK) == Ok(0), "fcntl F_SETFL sets O_NONBLOCK");
    expect(
        fd::fcntl(fd, F_GETFL, 0).is_ok_and(|flags| flags & O_NONBLOCK != 0),
        "fcntl F_SETFL took effect",
    );
    expect(fd::fcntl(fd, F_SETFL, flags) == Ok(0), "fcntl F_SETFL restores the flags");

    let copy = fd::fcntl(fd, F_DUPFD, 10);
    expect(
        copy.is_ok_and(|copy| copy >= 10),
        "fcntl F_DUPFD returns a descriptor at or above the minimum",
    );
    if let Ok(copy) = copy {
        expect(fd::close(copy).is_ok(), "close the F_DUPFD copy");
    }

    let copy = fd::fcntl(fd, F_DUPFD_CLOEXEC, 10);
    expect(copy.is_ok_and(|copy| copy >= 10), "fcntl F_DUPFD_CLOEXEC observes the minimum");
    if let Ok(copy) = copy {
        expect(fd::fcntl(copy, F_GETFD, 0) == Ok(FD_CLOEXEC), "F_DUPFD_CLOEXEC sets FD_CLOEXEC");
        expect(fd::close(copy).is_ok(), "close the F_DUPFD_CLOEXEC copy");
    }

    expect(
        is_err(fd::fcntl(fd, 999, 0), Errno::EINVAL),
        "fcntl rejects an unknown command with EINVAL",
    );
    expect(is_err(fd::fcntl(-1, F_GETFD, 0), Errno::EBADF), "fcntl of a bad fd fails with EBADF");
    expect(fd::close(fd).is_ok(), "close the fcntl test file");
    expect(fs::unlink(FILE_FCNTL).is_ok(), "unlink the fcntl test file");
}

fn test_read_back() {
    const WANT: [u8; 11] = *b"hello\0\0\0\0\0X";
    let mut buf = [b'z'; 64];

    let fd = fd::open(FILE_A, O_RDONLY, 0);
    expect(fd.is_ok(), "open an existing file read-only");
    let Ok(fd) = fd else {
        return;
    };

    expect(fd::read(fd, &mut buf) == Ok(11), "read returns the file size");
    expect(buf[..11] == WANT, "read returns the bytes and a zero hole");
    expect(buf[11] == b'z', "read writes nothing past the count it returns");
    expect(fd::read(fd, &mut buf) == Ok(0), "read at end of file returns 0");
    expect(fd::read(fd, &mut []) == Ok(0), "read into an empty buffer returns 0");
    expect(is_err(fd::write(fd, b"x"), Errno::EBADF), "write to a read-only fd fails with EBADF");

    expect(fd::lseek(fd, 2, SEEK_SET) == Ok(2), "lseek back into the file");
    expect(fd::read(fd, &mut buf[..3]) == Ok(3) && &buf[..3] == b"llo", "read after lseek");
    expect(fd::lseek(fd, -1, SEEK_CUR) == Ok(4), "lseek SEEK_CUR backwards");
    expect(fd::read(fd, &mut buf[..1]) == Ok(1) && buf[0] == b'o', "read after a relative seek");
    expect(fd::lseek(fd, -3, SEEK_END) == Ok(8), "lseek SEEK_END backwards");

    let by_fd = fs::fstat(fd);
    let by_path = fs::stat(FILE_A);
    let by_lpath = fs::lstat(FILE_A);
    expect(by_fd.is_ok(), "fstat for comparison");
    expect(by_path.is_ok(), "stat an existing file");
    expect(by_lpath.is_ok(), "lstat an existing file");
    if let (Ok(by_fd), Ok(by_path), Ok(by_lpath)) = (by_fd, by_path, by_lpath) {
        expect(
            by_path.st_ino == by_fd.st_ino && by_path.st_dev == by_fd.st_dev,
            "stat and fstat see the same inode",
        );
        expect(by_lpath.st_ino == by_fd.st_ino, "lstat of a regular file follows nothing");
        expect(by_path.st_size == 11 && by_lpath.st_size == 11, "stat and lstat sizes");
        expect(by_path.st_mode == by_fd.st_mode && by_path.st_uid == by_fd.st_uid, "stat and fstat agree");
    }

    expect(fd::close(fd).is_ok(), "close the read-only fd");
}

fn test_flags() {
    let mut buf = [0u8; 16];

    let fd = fd::open(FILE_B, O_WRONLY | O_CREAT | O_TRUNC, 0o644);
    expect(fd.is_ok(), "open O_CREAT|O_TRUNC");
    let Ok(fd) = fd else {
        return;
    };
    expect(fd::write(fd, b"abcdef") == Ok(6), "write for the truncation test");
    expect(fd::close(fd).is_ok(), "close after writing");

    let fd = fd::open(FILE_B, O_WRONLY | O_APPEND, 0);
    expect(fd.is_ok(), "open O_APPEND");
    if let Ok(fd) = fd {
        expect(fd::lseek(fd, 0, SEEK_SET) == Ok(0), "lseek to the start of an append fd");
        expect(fd::write(fd, b"gh") == Ok(2), "write on an append fd");
        expect(fs::fstat(fd).is_ok_and(|st| st.st_size == 8), "O_APPEND writes at the end");
        expect(fd::close(fd).is_ok(), "close the append fd");
    }

    if let Ok(fd) = fd::open(FILE_B, O_RDONLY, 0) {
        expect(
            fd::read(fd, &mut buf) == Ok(8) && &buf[..8] == b"abcdefgh",
            "appended bytes follow the original ones",
        );
        expect(fd::close(fd).is_ok(), "close after the append check");
    }

    let fd = fd::open(FILE_B, O_WRONLY | O_TRUNC, 0);
    expect(fd.is_ok(), "open O_TRUNC of an existing file");
    if let Ok(fd) = fd {
        expect(fs::fstat(fd).is_ok_and(|st| st.st_size == 0), "O_TRUNC empties the file");
        expect(fd::close(fd).is_ok(), "close the truncated fd");
    }
    expect(fs::unlink(FILE_B).is_ok(), "unlink the second file");
}

/// `write_all` finishes a write the kernel cut short, and stops at the first error:
/// a pipe that nobody reads takes 64 KiB and then reports `EAGAIN`.
fn test_partial_writes() {
    let data = alloc::vec![0x5au8; 100_000];
    let mut sink = [0u8; 4096];

    let Ok([reader, writer]) = fd::pipe2(O_CLOEXEC | O_NONBLOCK) else {
        expect(false, "partial writes: pipe2");
        return;
    };
    let first = fd::write(writer, &data);
    expect(
        first.is_ok_and(|n| n > 0 && n < data.len()),
        "a write larger than a pipe is cut short",
    );
    expect(is_err(fd::write(writer, &data), Errno::EAGAIN), "a full pipe reports EAGAIN");
    expect(
        is_err(fd::write_all(writer, &data), Errno::EAGAIN),
        "write_all on a full pipe fails with EAGAIN",
    );

    let mut drained = 0;
    while let Ok(n) = fd::read(reader, &mut sink) {
        if n == 0 {
            break;
        }
        drained += n;
    }
    expect(Ok(drained) == first, "the pipe held exactly the bytes the short write reported");
    expect(fd::write_all(writer, &data[..5000]).is_ok(), "write_all into the drained pipe");
    let mut got = 0;
    while let Ok(n) = fd::read(reader, &mut sink) {
        if n == 0 {
            break;
        }
        got += n;
    }
    expect(got == 5000, "write_all wrote every byte");
    let _ = fd::close(writer);
    expect(fd::read(reader, &mut sink) == Ok(0), "a pipe with no writer is at end of file");
    let _ = fd::close(reader);
}

fn test_errors() {
    let longname = [b'n'; 300];
    let mut c = [0u8; 1];

    expect_open_err(MISSING, O_RDONLY, Errno::ENOENT, "open a missing file fails with ENOENT");
    expect_open_err(
        FILE_A_CHILD,
        O_RDONLY,
        Errno::ENOTDIR,
        "open through a regular file fails with ENOTDIR",
    );
    expect_open_err(b".", O_WRONLY, Errno::EISDIR, "open a directory for writing fails with EISDIR");
    expect_open_err(
        FILE_A,
        O_RDONLY | O_DIRECTORY,
        Errno::ENOTDIR,
        "open O_DIRECTORY of a regular file fails with ENOTDIR",
    );
    expect_open_err(&longname, O_RDONLY, Errno::ENAMETOOLONG, "open a 300-byte name fails with ENAMETOOLONG");
    expect_open_err(b"", O_RDONLY, Errno::ENOENT, "open an empty path fails with ENOENT");

    // What sloplibc checks itself before the kernel sees the path: no NUL byte (the
    // kernel would silently use a shorter path) and room for the terminator.
    {
        // "././[...]/." names the current directory with any length.
        let mut dots = [b'/'; PATH_MAX];
        for byte in dots.iter_mut().step_by(2) {
            *byte = b'.';
        }
        expect_open_err(b"slop-file-a\0x", O_RDONLY, Errno::EINVAL, "open a path with a NUL byte fails with EINVAL");
        expect(is_err(fs::stat(b"slop-file-a\0"), Errno::EINVAL), "stat a path with a NUL byte fails with EINVAL");
        expect(
            fs::stat(&dots[..PATH_MAX - 1]).is_ok_and(|st| st.is_dir()),
            "a path of PATH_MAX - 1 bytes reaches the kernel",
        );
        expect(
            is_err(fs::stat(&dots), Errno::ENAMETOOLONG),
            "a path of PATH_MAX bytes fails with ENAMETOOLONG",
        );
        expect(
            is_err(fs::rename(FILE_A, &dots), Errno::ENAMETOOLONG)
                && is_err(fs::rename(&dots, FILE_A), Errno::ENAMETOOLONG),
            "either path of a two-path call is checked",
        );
    }

    expect(is_err(fs::stat(MISSING), Errno::ENOENT), "stat a missing file fails with ENOENT");
    expect(
        is_err(fs::stat(FILE_A_CHILD), Errno::ENOTDIR),
        "stat through a regular file fails with ENOTDIR",
    );
    expect(
        is_err(fs::stat(&longname), Errno::ENAMETOOLONG),
        "stat a 300-byte name fails with ENAMETOOLONG",
    );
    expect(is_err(fs::lstat(MISSING), Errno::ENOENT), "lstat a missing file fails with ENOENT");
    expect(is_err(fs::fstat(-1), Errno::EBADF), "fstat a bad fd fails with EBADF");

    expect(is_err(fd::read(-1, &mut c), Errno::EBADF), "read a bad fd fails with EBADF");
    expect(is_err(fd::write(-1, &c), Errno::EBADF), "write a bad fd fails with EBADF");
    expect(is_err(fd::close(-1), Errno::EBADF), "close a bad fd fails with EBADF");
    expect(is_err(fd::lseek(-1, 0, SEEK_SET), Errno::EBADF), "lseek a bad fd fails with EBADF");
    expect(is_err(fs::unlink(MISSING), Errno::ENOENT), "unlink a missing file fails with ENOENT");
    expect(is_err(fd::dup2(-1, 100), Errno::EBADF), "dup2 of a bad fd fails with EBADF");

    expect(fs::stat(b".").is_ok_and(|st| st.is_dir()), "stat of . is a directory");
    let fd = fd::open(b".", O_RDONLY | O_DIRECTORY, 0);
    expect(fd.is_ok(), "open . O_DIRECTORY");
    if let Ok(fd) = fd {
        expect(is_err(fd::read(fd, &mut c), Errno::EISDIR), "read from a directory fd fails with EISDIR");
        expect(fd::close(fd).is_ok(), "close the directory fd");
    }

    // A pipe has no position.
    if let Ok([reader, writer]) = fd::pipe() {
        expect(is_err(fd::lseek(reader, 0, SEEK_CUR), Errno::ESPIPE), "lseek on a pipe fails with ESPIPE");
        expect(fs::fstat(reader).is_ok_and(|st| st.is_fifo()), "fstat of a pipe reports a FIFO");
        let _ = fd::close(reader);
        let _ = fd::close(writer);
    } else {
        expect(false, "pipe for the ESPIPE check");
    }

    // lstat versus stat on a symlink. /proc is mounted on the host only.
    if !harness::is_init() {
        expect(
            fs::lstat(b"/proc/self/exe").is_ok_and(|st| st.is_symlink()),
            "lstat does not follow a symlink",
        );
        expect(fs::stat(b"/proc/self/exe").is_ok_and(|st| st.is_file()), "stat follows a symlink");
        expect(
            fs::stat(b"/dev/null").is_ok_and(|st| {
                st.is_char_device() && fs::dev_major(st.st_rdev) == 1 && fs::dev_minor(st.st_rdev) == 3
            }),
            "stat of /dev/null reports character device 1:3",
        );
    }
    expect(fs::makedev(1, 3) == 0x103, "makedev of small numbers");
    {
        let dev = fs::makedev(0x12345, 0x6789a);
        expect(
            fs::dev_major(dev) == 0x12345 && fs::dev_minor(dev) == 0x6789a,
            "makedev round-trips large major and minor numbers",
        );
    }
}

/// An anonymous memory file behaves like a regular file without a name.
fn test_memfd() {
    let fd: sloplibc::Result<Fd> = fd::memfd_create(b"slop-memfd", fd::MFD_CLOEXEC);
    expect(fd.is_ok(), "memfd_create returns a descriptor");
    let Ok(fd) = fd else {
        return;
    };
    let mut buf = [0u8; 8];
    expect(fd::fcntl(fd, F_GETFD, 0) == Ok(FD_CLOEXEC), "MFD_CLOEXEC sets FD_CLOEXEC");
    expect(fd::write(fd, b"memory") == Ok(6), "write to a memfd");
    expect(fd::lseek(fd, 0, SEEK_SET) == Ok(0), "rewind a memfd");
    expect(fd::read(fd, &mut buf) == Ok(6) && &buf[..6] == b"memory", "read back from a memfd");
    expect(fs::fstat(fd).is_ok_and(|st| st.is_file() && st.st_size == 6), "fstat of a memfd");
    expect(fd::close(fd).is_ok(), "close the memfd");
}

/// flock locks belong to an open file description: a second open of the same file
/// competes with the first, and `LOCK_NB` turns waiting into `EAGAIN`.
fn test_flock() {
    let first = fd::open(FILE_LOCK, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0o600);
    let second = fd::open(FILE_LOCK, O_RDONLY | O_CLOEXEC, 0);
    expect(first.is_ok() && second.is_ok(), "flock: open the lock file twice");
    if let (Ok(first), Ok(second)) = (first, second) {
        expect(fd::flock(first, LOCK_EX).is_ok(), "flock LOCK_EX on a free file");
        expect(fd::flock(first, LOCK_EX | LOCK_NB).is_ok(), "flock LOCK_EX again on the same open file");
        expect(
            is_err(fd::flock(second, LOCK_EX | LOCK_NB), Errno::EAGAIN),
            "flock LOCK_EX|LOCK_NB of a locked file fails with EAGAIN",
        );
        expect(
            is_err(fd::flock(second, LOCK_SH | LOCK_NB), Errno::EWOULDBLOCK),
            "flock LOCK_SH|LOCK_NB of an exclusively locked file fails with EWOULDBLOCK",
        );
        expect(fd::flock(first, LOCK_UN).is_ok(), "flock LOCK_UN releases the lock");
        expect(fd::flock(second, LOCK_SH | LOCK_NB).is_ok(), "flock LOCK_SH after the release");
        expect(fd::flock(first, LOCK_SH | LOCK_NB).is_ok(), "two shared locks coexist");
        expect(
            is_err(fd::flock(first, LOCK_EX | LOCK_NB), Errno::EAGAIN),
            "flock cannot upgrade to LOCK_EX while another shared lock is held",
        );
        expect(fd::close(second).is_ok(), "close the second descriptor");
        expect(fd::flock(first, LOCK_EX | LOCK_NB).is_ok(), "closing releases the other lock");
        expect(is_err(fd::flock(first, 0), Errno::EINVAL), "flock with no operation fails with EINVAL");
        expect(
            is_err(fd::flock(first, LOCK_SH | LOCK_EX), Errno::EINVAL),
            "flock with two operations fails with EINVAL",
        );
        expect(fd::close(first).is_ok(), "close the lock file");
    } else {
        for fd in [first, second].into_iter().flatten() {
            let _ = fd::close(fd);
        }
    }
    expect(is_err(fd::flock(-1, LOCK_EX), Errno::EBADF), "flock of fd -1 fails with EBADF");
    expect(fs::unlink(FILE_LOCK).is_ok(), "unlink the lock file");
}

pub fn run() {
    test_create_write_seek();
    test_fcntl();
    test_read_back();
    test_flags();
    test_partial_writes();
    test_errors();
    test_memfd();
    test_flock();

    expect(fs::unlink(FILE_A).is_ok(), "unlink the test file");
    expect(is_err(fs::stat(FILE_A), Errno::ENOENT), "stat after unlink fails with ENOENT");
}
