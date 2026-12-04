//! Buffered streams (D-015): open modes, buffering, reads and writes of every size,
//! the error and end-of-file indicators, flushing and closing.
//!
//! Files are created in the current directory (see files.rs). The standard streams are
//! checked by [`run_std_streams`] on the host only, together with
//! scripts/tests/libc-test.sh, which feeds standard input and inspects standard output
//! and standard error.

use alloc::vec::Vec;
use core::fmt::Write;

use sloplibc::fd::{self, FD_CLOEXEC, F_GETFD, O_RDONLY};
use sloplibc::io::{self, Stream, BUFSIZ};
use sloplibc::{fs, Errno};

use crate::harness::{self, expect, is_err};

const FILE_S: &[u8] = b"slop-stdio-a";
const FILE_T: &[u8] = b"slop-stdio-b";
const FILE_C: &[u8] = b"slop-stdio-c";
const BIG: usize = 10_000;

fn file_size(path: &[u8]) -> i64 {
    fs::stat(path).map_or(-1, |st| st.st_size)
}

fn pattern() -> Vec<u8> {
    (0..BIG).map(|i| (i * 7 % 251) as u8).collect()
}

fn test_write_read() {
    const WANT: &[u8] = b"n=42 x\nline2\nZ\xffabc";
    let mut got = [0u8; 64];

    let f = Stream::open(FILE_S, b"w");
    expect(f.is_ok(), "open w creates a file");
    let Ok(mut f) = f else {
        return;
    };
    let word = "x";
    expect(writeln!(f, "n={} {}", 42, word).is_ok(), "formatted output to a stream");
    expect(f.write_all(b"line2\n").is_ok(), "write_all succeeds");
    expect(f.putc(b'Z').is_ok(), "putc succeeds");
    expect(f.putc(0xff).is_ok(), "putc of byte 0xff");
    expect(f.write(b"abc") == 3, "write returns the byte count");
    expect(f.write(b"") == 0 && !f.error(), "a write of nothing is not an error");
    expect(file_size(FILE_S) == 0, "a file stream is fully buffered");
    expect(!f.error() && !f.eof(), "no indicators after writing");
    expect(f.close().is_ok(), "close a written stream");
    expect(file_size(FILE_S) == WANT.len() as i64, "close flushes the buffer");

    let f = Stream::open(FILE_S, b"r");
    expect(f.is_ok(), "open r of an existing file");
    let Ok(mut f) = f else {
        return;
    };
    expect(f.getc() == Some(b'n') && f.getc() == Some(b'='), "getc reads bytes in order");
    let n = f.read(&mut got);
    expect(n == WANT.len() - 2 && got[..n] == WANT[2..], "read returns the rest of the file");
    expect(f.eof() && !f.error(), "a short read sets the end-of-file indicator");
    expect(f.getc().is_none(), "getc at end of file returns None");
    expect(f.read(&mut got) == 0, "read at end of file returns 0");
    f.clear_err();
    expect(!f.eof() && !f.error(), "clear_err clears the indicators");
    expect(f.read(&mut []) == 0 && !f.eof() && !f.error(), "a read of nothing changes nothing");
    expect(f.close().is_ok(), "close a read stream");

    // The end-of-file indicator is sticky (C17 7.21.7.1): after the file grows, reads
    // still report end of file until clear_err.
    if let Ok(mut f) = Stream::open(FILE_S, b"r") {
        while f.getc().is_some() {}
        let w = Stream::open(FILE_S, b"a");
        expect(w.is_ok(), "open a for the sticky end-of-file test");
        if let Ok(mut w) = w {
            expect(w.putc(b'+').is_ok(), "append after end of file");
            expect(w.close().is_ok(), "close the appending stream");
        }
        expect(f.getc().is_none() && f.eof(), "end of file stays set after the file grows");
        f.clear_err();
        expect(f.getc() == Some(b'+'), "after clear_err the new byte is read");
        expect(f.close().is_ok(), "close after the sticky end-of-file test");
    }

    // Byte 0xff is an ordinary byte, not the end of file.
    let f = Stream::open(FILE_S, b"rb");
    expect(f.is_ok(), "open rb");
    if let Ok(mut f) = f {
        while !matches!(f.getc(), None | Some(b'Z')) {}
        expect(f.getc() == Some(0xff), "getc returns byte 0xff");
        expect(f.close().is_ok(), "close after the 0xff check");
    }
}

fn test_read_line() {
    let Ok(mut f) = Stream::open(FILE_T, b"w") else {
        expect(false, "open w for the line tests");
        return;
    };
    let mut long = alloc::vec![b'L'; 3 * BUFSIZ];
    long.push(b'\n');
    expect(f.write_all(b"first\n\nthird").is_ok(), "write short lines");
    expect(f.close().is_ok(), "close after the short lines");

    let Ok(mut f) = Stream::open(FILE_T, b"r") else {
        expect(false, "open r for the line tests");
        return;
    };
    let mut line = Vec::new();
    expect(f.read_line(&mut line) == Ok(true) && line == b"first\n", "read_line reads one line");
    line.clear();
    expect(f.read_line(&mut line) == Ok(true) && line == b"\n", "read_line reads an empty line");
    line.clear();
    expect(
        f.read_line(&mut line) == Ok(true) && line == b"third",
        "read_line returns a last line without a newline",
    );
    expect(f.eof(), "the last line reached the end of file");
    expect(f.read_line(&mut line) == Ok(false) && line == b"third", "read_line at end of file appends nothing");
    expect(f.close().is_ok(), "close after the short lines");

    // A line longer than the buffer, then a byte after it.
    let Ok(mut f) = Stream::open(FILE_T, b"w") else {
        expect(false, "open w for the long line");
        return;
    };
    expect(f.write_all(&long).is_ok() && f.write_all(b"x").is_ok(), "write a long line");
    expect(f.close().is_ok(), "close after the long line");
    if let Ok(mut f) = Stream::open(FILE_T, b"r") {
        let mut line = Vec::new();
        line.extend_from_slice(b"kept:");
        expect(
            f.read_line(&mut line) == Ok(true) && line[..5] == *b"kept:" && line[5..] == long[..],
            "read_line appends a line longer than the buffer",
        );
        expect(f.getc() == Some(b'x') && f.getc().is_none(), "read_line stops after the newline");
        expect(f.close().is_ok(), "close after the long line");
    }

    // A read error before anything was read is reported, not taken for end of file.
    if let Ok(mut w) = Stream::open(FILE_T, b"a") {
        let mut line = Vec::new();
        expect(is_err(w.read_line(&mut line), Errno::EBADF), "read_line on a write-only stream fails");
        expect(line.is_empty(), "a failed read_line appends nothing");
        expect(w.close().is_ok(), "close after the failed read_line");
    }
    expect(fs::unlink(FILE_T).is_ok(), "unlink after the line tests");
}

fn test_large() {
    let pattern = pattern();
    let mut back = alloc::vec![0u8; BIG + 16];

    let f = Stream::open(FILE_S, b"w");
    expect(f.is_ok(), "open w for the large test");
    let Ok(mut f) = f else {
        return;
    };
    // A small buffered write, then one larger than the buffer, then a small one: the
    // bytes must land in order.
    expect(f.write(b"HEAD") == 4, "write before a large write");
    expect(f.write(&pattern) == BIG, "write larger than the buffer");
    expect(f.write(b"TAIL") == 4, "write after a large write");
    // Exactly the buffer size goes straight through, after what is pending.
    expect(f.write(&pattern[..BUFSIZ]) == BUFSIZ, "write of exactly the buffer size");
    expect(f.close().is_ok(), "close after the large write");
    expect(file_size(FILE_S) == (BIG + 8 + BUFSIZ) as i64, "large file size");

    let f = Stream::open(FILE_S, b"r");
    expect(f.is_ok(), "open r for the large test");
    let Ok(mut f) = f else {
        return;
    };
    let mut got = f.read(&mut back[..1]);
    got += f.read(&mut back[1..5001]); // buffered part, then a direct read
    got += f.read(&mut back[got..got + 7]); // small read after a direct one
    let rest = back.len() - got;
    got += f.read(&mut back[got..got + rest]);
    expect(got == BIG + 16, "mixed-size reads fill the buffer");
    let ok = back[..4] == *b"HEAD" && back[4..4 + BIG] == pattern[..] && back[4 + BIG..8 + BIG] == *b"TAIL";
    expect(ok, "mixed-size reads return the bytes in order");
    expect(back[8 + BIG..] == pattern[..8], "the read continues into the last write");
    let mut tail = alloc::vec![0u8; BUFSIZ];
    expect(f.read(&mut tail) == BUFSIZ - 8 && f.eof(), "the last read stops at end of file");
    expect(tail[..BUFSIZ - 8] == pattern[8..BUFSIZ], "the last read returns the remaining bytes");
    expect(f.close().is_ok(), "close after the large read");
}

fn test_modes() {
    const BAD: [&[u8]; 11] = [b"", b"z", b"rw", b"r++", b"rbb", b"rx", b"ax", b"w+x+", b"wxx", b"R", b"+r"];
    let mut got = [0u8; 32];

    if let Ok(mut f) = Stream::open(FILE_T, b"w") {
        expect(f.write_all(b"0123456789").is_ok(), "write for the mode tests");
        expect(f.close().is_ok(), "close for the mode tests");
    }

    // r+: read, then write in place; the switch gives back the read-ahead.
    let f = Stream::open(FILE_T, b"r+");
    expect(f.is_ok(), "open r+");
    if let Ok(mut f) = f {
        expect(f.read(&mut got[..2]) == 2 && got[..2] == *b"01", "r+ reads");
        expect(f.write(b"XY") == 2, "r+ writes after reading");
        expect(f.getc() == Some(b'4'), "r+ reads after writing, at the right position");
        expect(f.close().is_ok(), "close r+");
    }
    if let Ok(mut f) = Stream::open(FILE_T, b"r") {
        expect(
            f.read(&mut got) == 10 && got[..10] == *b"01XY456789",
            "r+ overwrote two bytes in place",
        );
        expect(f.close().is_ok(), "close after the r+ check");
    }

    // a: always at the end; a+ reads from the start.
    let f = Stream::open(FILE_T, b"a");
    expect(f.is_ok(), "open a");
    if let Ok(mut f) = f {
        expect(f.write_all(b"ab").is_ok(), "a appends");
        expect(f.close().is_ok(), "close a");
        expect(file_size(FILE_T) == 12, "a wrote at the end");
    }
    let f = Stream::open(FILE_T, b"a+");
    expect(f.is_ok(), "open a+");
    if let Ok(mut f) = f {
        expect(f.getc() == Some(b'0'), "a+ reads from the start");
        expect(f.write_all(b"cd").is_ok() && f.flush().is_ok(), "a+ writes");
        expect(file_size(FILE_T) == 14, "a+ writes at the end");
        expect(f.close().is_ok(), "close a+");
    }

    // w+: truncates, and reading after writing first flushes.
    let f = Stream::open(FILE_T, b"w+");
    expect(f.is_ok(), "open w+");
    if let Ok(mut f) = f {
        expect(file_size(FILE_T) == 0, "w+ truncates");
        expect(f.write_all(b"hello").is_ok(), "w+ writes");
        expect(f.getc().is_none() && f.eof(), "w+ read at the write position is end of file");
        expect(file_size(FILE_T) == 5, "switching to reading flushes the output");
        expect(f.close().is_ok(), "close w+");
    }

    expect(
        Stream::open(FILE_T, b"wx").is_err_and(|error| error == Errno::EEXIST),
        "open wx of an existing file fails with EEXIST",
    );
    expect(fs::unlink(FILE_T).is_ok(), "unlink for wx");
    let f = Stream::open(FILE_T, b"w+bx");
    expect(f.is_ok(), "open w+bx creates a new file");
    if let Ok(f) = f {
        expect(f.close().is_ok(), "close w+bx");
    }

    let mut ok = true;
    for mode in BAD {
        ok &= Stream::open(FILE_T, mode).is_err_and(|error| error == Errno::EINVAL);
    }
    expect(ok, "open with an invalid mode fails with EINVAL");
    expect(
        Stream::open(FILE_T, b"r\0").is_err_and(|error| error == Errno::EINVAL),
        "a mode with a NUL byte fails with EINVAL",
    );

    expect(
        Stream::open(b"slop-stdio-missing", b"r").is_err_and(|error| error == Errno::ENOENT),
        "open r of a missing file fails with ENOENT",
    );
    expect(
        Stream::open(b".", b"w").is_err_and(|error| error == Errno::EISDIR),
        "open w of a directory fails with EISDIR",
    );

    expect(fs::unlink(FILE_T).is_ok(), "unlink after the mode tests");
}

fn test_wrong_direction() {
    let mut c = [0u8; 1];
    let r = Stream::open(FILE_S, b"r");
    let w = Stream::open(FILE_T, b"w");

    expect(r.is_ok() && w.is_ok(), "open for the direction tests");
    if let (Ok(mut r), Ok(mut w)) = (r, w) {
        expect(
            w.read(&mut c) == 0 && w.error() && w.last_error() == Errno::EBADF,
            "read on a write-only stream fails with EBADF",
        );
        w.clear_err();
        expect(
            w.getc().is_none() && w.error() && w.last_error() == Errno::EBADF,
            "getc on a write-only stream fails with EBADF",
        );
        w.clear_err();

        expect(
            r.write(b"x") == 0 && r.error() && r.last_error() == Errno::EBADF,
            "write on a read-only stream fails with EBADF",
        );
        r.clear_err();
        expect(is_err(r.putc(b'x'), Errno::EBADF), "putc on a read-only stream fails with EBADF");
        expect(is_err(r.write_all(b"x"), Errno::EBADF), "write_all on a read-only stream fails with EBADF");
        expect(
            write!(r, "{}", 1).is_err() && r.last_error() == Errno::EBADF,
            "formatted output to a read-only stream fails with EBADF",
        );
        r.clear_err();
        expect(w.write(b"") == 0 && !w.error(), "a write of nothing is not an error");
        expect(r.close().is_ok(), "close after the direction tests (r)");
        expect(w.close().is_ok(), "close after the direction tests (w)");
    }
    expect(fs::unlink(FILE_T).is_ok(), "unlink after the direction tests");
}

/// `flush_all` reaches every open stream; a closed stream must be off the list (the
/// debug allocator would catch a walk through freed memory).
fn test_flush_all() {
    let a = Stream::open(FILE_S, b"w");
    let b = Stream::open(FILE_T, b"w");
    let c = Stream::open(FILE_C, b"w");

    expect(a.is_ok() && b.is_ok() && c.is_ok(), "open three streams");
    let (Ok(mut a), Ok(mut b), Ok(mut c)) = (a, b, c) else {
        return;
    };
    expect(
        a.write_all(b"aa").is_ok() && b.write_all(b"bbb").is_ok() && c.write_all(b"c").is_ok(),
        "write to three streams",
    );
    expect(b.close().is_ok(), "close the middle stream");
    expect(io::flush_all().is_ok(), "flush_all succeeds");
    expect(
        file_size(FILE_S) == 2 && file_size(FILE_C) == 1,
        "flush_all flushes every open stream",
    );
    expect(file_size(FILE_T) == 3, "close flushed the middle stream");
    expect(a.close().is_ok(), "close the first stream");

    // Dropping a stream flushes and closes it, and takes it off the list.
    expect(c.write_all(b"cc").is_ok(), "write before the drop");
    let c_fd = c.fd();
    drop(c);
    expect(file_size(FILE_C) == 3, "dropping a stream flushes it");
    expect(is_err(fd::close(c_fd), Errno::EBADF), "dropping a stream closes its descriptor");
    expect(io::flush_all().is_ok(), "flush_all after the drop");
    expect(
        fs::unlink(FILE_T).is_ok() && fs::unlink(FILE_C).is_ok(),
        "unlink flush-all files",
    );
}

/// D-015: every stream from `Stream::open` is close-on-exec.
fn test_cloexec() {
    let f = Stream::open(FILE_S, b"r");
    expect(f.is_ok(), "open for the close-on-exec check");
    if let Ok(f) = f {
        expect(fd::fcntl(f.fd(), F_GETFD, 0) == Ok(FD_CLOEXEC), "open sets O_CLOEXEC");
        expect(f.close().is_ok(), "close after the close-on-exec check");
    }
}

/// A stream over a descriptor the caller opened owns it from then on.
fn test_from_fd() {
    let Ok(raw) = fd::open(FILE_S, O_RDONLY, 0) else {
        expect(false, "open a descriptor for from_fd");
        return;
    };
    expect(fd::fcntl(raw, F_GETFD, 0) == Ok(0), "the raw descriptor has no FD_CLOEXEC");
    expect(
        Stream::from_fd(raw, b"z").is_err_and(|error| error == Errno::EINVAL),
        "from_fd with an invalid mode fails with EINVAL",
    );
    let f = Stream::from_fd(raw, b"r");
    expect(f.is_ok(), "from_fd wraps a descriptor");
    if let Ok(mut f) = f {
        expect(f.fd() == raw, "the stream uses the given descriptor");
        expect(fd::fcntl(raw, F_GETFD, 0) == Ok(0), "from_fd leaves the descriptor's flags alone");
        expect(f.getc() == Some(b'a'), "from_fd reads through the descriptor");
        expect(
            is_err(f.putc(b'x'), Errno::EBADF),
            "the mode of from_fd decides that the stream only reads",
        );
        expect(f.close().is_ok(), "close a from_fd stream");
        expect(is_err(fd::close(raw), Errno::EBADF), "closing the stream closed the descriptor");
    }
}

/// `flush` on a stream that was last read gives the unread input back to a seekable
/// file, so the descriptor's offset matches what the program consumed.
fn test_flush_input() {
    let Ok(mut f) = Stream::open(FILE_S, b"r") else {
        expect(false, "open for the input flush");
        return;
    };
    expect(f.getc() == Some(b'a'), "read one byte");
    expect(fd::lseek(f.fd(), 0, fd::SEEK_CUR) == Ok(2), "the stream read ahead to the end");
    expect(f.flush().is_ok(), "flush a read stream");
    expect(fd::lseek(f.fd(), 0, fd::SEEK_CUR) == Ok(1), "flush moved the offset back to the logical position");
    expect(f.getc() == Some(b'a') && f.getc().is_none() && f.eof(), "reading continues at the logical position");
    expect(f.close().is_ok(), "close after the input flush");
}

/// /dev/full fails every write with ENOSPC. Host only: the image has no /dev.
fn test_write_errors() {
    if harness::is_init() {
        return;
    }
    let pattern = pattern();
    let f = Stream::open(b"/dev/full", b"w");
    expect(f.is_ok(), "open /dev/full");
    let Ok(mut f) = f else {
        return;
    };
    expect(f.write_all(b"buffered").is_ok(), "a buffered write to /dev/full succeeds");
    expect(is_err(f.flush(), Errno::ENOSPC) && f.error(), "flush to /dev/full fails with ENOSPC");
    expect(f.last_error() == Errno::ENOSPC, "last_error names the failure");
    expect(f.flush().is_ok(), "the failed bytes were dropped, so a second flush succeeds");
    f.clear_err();
    expect(
        f.write(&pattern) == 0 && f.error() && f.last_error() == Errno::ENOSPC,
        "a direct write to /dev/full fails with ENOSPC",
    );
    f.clear_err();
    let late = "late";
    expect(write!(f, "{late}").is_ok(), "formatted output into the buffer succeeds");
    expect(is_err(f.close(), Errno::ENOSPC), "close reports the failed flush");
    expect(io::flush_all().is_ok(), "the closed stream is off the flush list");
}

/// Under the low RLIMIT_AS run: with the heap exhausted, opening a stream fails with
/// `ENOMEM`, and so does `read_line` when the line cannot grow.
fn test_enomem() {
    if !harness::malloc_limited() {
        return;
    }
    let reader = Stream::open(FILE_S, b"r");
    let mut line: Vec<u8> = Vec::new();

    // Down to the smallest block, so that even the first few bytes of a line fail.
    let hog = harness::exhaust_heap(16);
    expect(
        Stream::open(FILE_T, b"w").is_err_and(|error| error == Errno::ENOMEM),
        "open with no memory fails with ENOMEM",
    );
    expect(file_size(FILE_T) == -1, "a failed open creates no file");
    if let Ok(mut reader) = reader {
        expect(is_err(reader.read_line(&mut line), Errno::ENOMEM), "read_line with no memory fails with ENOMEM");
        expect(line.is_empty(), "a failed read_line appends nothing");
        harness::release_heap(hog);
        expect(
            reader.read_line(&mut line) == Ok(true) && line.starts_with(b"aa"),
            "read_line works again and lost no input",
        );
        expect(reader.close().is_ok(), "close the reader after the ENOMEM test");
    } else {
        harness::release_heap(hog);
        expect(false, "open a reader for the ENOMEM test");
    }

    let f = Stream::open(FILE_T, b"w");
    expect(f.is_ok(), "open works again after memory is freed");
    if let Ok(f) = f {
        expect(f.close().is_ok() && fs::unlink(FILE_T).is_ok(), "close after the ENOMEM test");
    }
}

pub fn run() {
    test_write_read();
    test_read_line();
    test_large();
    test_modes();
    test_wrong_direction();
    test_flush_all();
    // From here on FILE_S holds "aa".
    test_cloexec();
    test_from_fd();
    test_flush_input();
    test_write_errors();
    test_enomem();
    expect(fs::unlink(FILE_S).is_ok(), "unlink the stdio test file");
}

/// Host only, with standard input from the script (`slop-stdin\nline 2\n`). The script
/// compares the whole of standard output: the line written through the stream must
/// precede a raw write (line buffering), and "prompt-order AB" proves that reading
/// standard input flushed the pending "A" before the raw write of "B".
pub fn run_std_streams() {
    const WANT_IN: &[u8] = b"slop-stdin\nline 2\n";
    let mut out = io::stdout();
    let mut input = io::stdin();

    sloplibc::print!("libc-test: stdout {} {}", 42, "ok");
    expect(out.putc(b' ').is_ok(), "putc to standard output");
    expect(out.write_all(b"puts\n").is_ok(), "write_all of a line to standard output");
    // Line buffering: the newline already flushed, so this raw write must come out
    // after that line.
    expect(fd::write(fd::STDOUT, b"libc-test: line-buffered\n") == Ok(25), "raw write after the line");
    expect(!out.error(), "standard output has no error");
    expect(io::stdout().fd() == fd::STDOUT && io::stderr().fd() == fd::STDERR, "standard descriptors");

    sloplibc::print!("libc-test: prompt-order A");
    let first = input.getc();
    expect(fd::write(fd::STDOUT, b"B\n") == Ok(2), "raw write after the prompt");
    let mut got = Vec::new();
    if let Some(byte) = first {
        got.push(byte);
        let mut line = Vec::new();
        while input.read_line(&mut line) == Ok(true) {}
        got.extend_from_slice(&line);
    }
    expect(got == WANT_IN, "standard input reads to the end");
    expect(input.eof() && !input.error(), "standard input end-of-file indicator");
    expect(input.getc().is_none(), "standard input stays at end of file");
}
