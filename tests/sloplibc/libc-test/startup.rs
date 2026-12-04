//! Process start and end, the raw syscall layer, the memory functions and the heap
//! allocator.
//!
//! [`host_mode`] holds the separate modes that scripts/tests/libc-test.sh selects with
//! argv[1]: each checks behaviour that is only visible from outside the process (exit
//! status, what reached stdout and stderr, and in which order).

use alloc::boxed::Box;
use alloc::vec::Vec;
use core::ffi::c_void;
use core::fmt::Write;
use core::hint::black_box;

use sloplibc::errno::{check, syscall_failed};
use sloplibc::signal::{self, SigSet};
use sloplibc::{arch, env, fd, heap, io, mem, print, process, rt, Errno};

use crate::env::duplicate_mode;
use crate::harness::{self, expect, is_err};

fn at_first() {
    print!("[first]");
}

fn at_second() {
    print!("[second]");
}

fn at_late() {
    print!("[late]");
}

/// Registered during exit: must still run, after the handler that registered it.
fn at_registers() {
    print!("[registers]");
    let _ = rt::atexit(at_late);
}

fn at_noop() {}

/// Standard error must be unbuffered, so the formatted text reaches descriptor 2
/// before the raw write that follows it.
fn stderr_order() -> i32 {
    sloplibc::eprint!("libc-test: {} ", "stderr");
    if io::stderr().error() {
        return 1;
    }
    if fd::write(fd::STDERR, b"order\n") == Ok(6) {
        0
    } else {
        1
    }
}

/// Handlers run in reverse order, then the streams are flushed: "[buffered]" was
/// printed first but only reaches the file at exit, after the handlers' text in the
/// same buffer. 32 registrations fit, the 33rd fails.
fn exit_with_handlers() -> i32 {
    print!("[buffered]");
    if rt::atexit(at_first).is_err()
        || rt::atexit(at_second).is_err()
        || rt::atexit(at_registers).is_err()
    {
        return 1;
    }
    for _ in 3..32 {
        if rt::atexit(at_noop).is_err() {
            return 1;
        }
    }
    if rt::atexit(at_noop) != Err(Errno::ENOMEM) {
        return 1;
    }
    rt::exit(3)
}

fn return_with_handler() -> i32 {
    if rt::atexit(at_first).is_err() {
        return 1;
    }
    print!("[returned]");
    5
}

fn abort_mode(blocked: bool) -> i32 {
    if blocked {
        let mut set = SigSet::empty();
        if set.add(signal::SIGABRT).is_err()
            || signal::sigprocmask(signal::SIG_BLOCK, Some(&set)).is_err()
        {
            return 1;
        }
    }
    // Must not appear: abort does not flush the streams.
    print!("[unflushed]");
    rt::abort()
}

/// A large read from standard input goes straight into the caller's buffer,
/// bypassing the stream's; it must still flush the pending prompt first.
fn stdin_direct_read() -> i32 {
    let mut big = [0u8; 2 * io::BUFSIZ];

    print!("libc-test: fread-prompt A");
    if io::stdout().error() {
        return 1;
    }
    let got = io::stdin().read(&mut big);
    if fd::write(fd::STDOUT, b"B\n") != Ok(2) {
        return 1;
    }
    if got == 18 && io::stdin().eof() {
        0
    } else {
        1
    }
}

/// Closing a standard stream flushes it; afterwards it fails with `EBADF` instead of
/// writing to whatever file is opened on that descriptor next.
fn stdout_closed() -> i32 {
    print!("[before]");
    if io::stdout().close().is_err() {
        return 1;
    }
    let mut out = io::stdout();
    if out.write(b"[after]") != 0 || !out.error() || out.last_error() != Errno::EBADF {
        return 2;
    }
    if !is_err(out.write_all(b"x"), Errno::EBADF) || write!(out, "{}", 1).is_ok() {
        return 3;
    }
    print!("[after]");
    0
}

/// An allocation through `alloc` that cannot be satisfied is a panic: one line on
/// standard error and death by SIGABRT, with nothing flushed. (Raw `heap::malloc`
/// and `try_reserve` report the failure instead; see `allocator`.)
fn alloc_failure() -> i32 {
    print!("[unflushed]");
    // 2^62 bytes is a valid layout (below isize::MAX) but far beyond the x86_64 user
    // address space, so the allocator refuses it whatever the kernel's overcommit
    // policy.
    let mut huge: Vec<u8> = Vec::with_capacity(black_box(1usize << 62));
    huge.push(1);
    black_box(&huge);
    1
}

/// The host-only modes selected by argv[1] (termination, stream ordering). Returns
/// the exit status of a mode that ran, or `None` for the normal test run.
pub fn host_mode() -> Option<i32> {
    if env::argc() != 2 {
        return None;
    }
    Some(match env::arg(1)? {
        b"slop-stderr-order" => stderr_order(),
        // Process termination (D-016).
        b"slop-exit" => exit_with_handlers(),
        b"slop-exit-return" => return_with_handler(),
        b"slop-abort" => abort_mode(false),
        b"slop-abort-blocked" => abort_mode(true),
        b"slop-stdin-fread" => stdin_direct_read(),
        b"slop-stdout-closed" => stdout_closed(),
        b"slop-alloc-failure" => alloc_failure(),
        // Run in a child by the environment and execv tests.
        b"slop-env-duplicates" => duplicate_mode(),
        b"slop-env-report" => crate::process::report_environment(),
        _ => return None,
    })
}

/// argc/argv, the environment array and the auxiliary vector, as the kernel left them
/// on the initial stack. Runs before any test changes the environment.
fn initial_stack() {
    let is_init = harness::is_init();
    let argc = env::argc();
    let arg0 = env::arg(0);
    let envp = env::environ();
    let mut env_count = 0;
    let mut has_first = false;
    let mut has_second = false;

    env::for_each(|entry| {
        env_count += 1;
        has_first |= entry == b"SLOP_TEST_ENV=ok";
        has_second |= entry == b"SLOP_SECOND=yes";
    });

    expect(argc >= 1, "argc is positive");
    expect(arg0.is_some_and(|name| !name.is_empty()), "argv[0] is present");
    expect(env::args().len() == argc && env::args().count() == argc, "argc matches the argv count");
    expect(env::arg(argc).is_none(), "there is no argument at index argc");
    expect(env::args().next() == arg0, "args starts with argv[0]");
    expect(!envp.is_null(), "envp is present");
    if envp.is_null() {
        return;
    }
    // SAFETY: the kernel lays out argv[0..argc], a NULL, then envp[0..n], a NULL, then
    // the auxiliary vector, all on the initial stack; the environment has not been
    // changed yet, so `envp` still points into that block.
    unsafe {
        expect((*envp.sub(1)).is_null(), "argv is NULL-terminated at argc");
        expect(
            arg0.is_some_and(|name| *envp.sub(argc + 1) == name.as_ptr()),
            "envp starts right after the argv terminator",
        );
        expect((*envp.add(env_count)).is_null(), "envp is NULL-terminated at its count");
        expect(
            env::auxv_ptr() == envp.add(env_count + 1).cast::<usize>(),
            "auxv starts right after the envp terminator",
        );
    }

    if !is_init {
        if argc >= 2 {
            expect(env::arg(1) == Some(b"slop-argv-sentinel"), "argv[1] is the sentinel argument");
        }
        expect(
            env_count == 2 || env_count == 3,
            "environment has the two or three controlled entries",
        );
        expect(has_first, "environment contains SLOP_TEST_ENV=ok");
        expect(has_second, "environment contains SLOP_SECOND=yes");
        expect(env::vars().len() == env_count, "vars returns every entry");
    }
    // PID 1 gets the kernel's environment; only the pointer chain is fixed.

    let aux = env::auxv_ptr();
    if !aux.is_null() {
        let mut found_null = false;
        let mut pagesz = 0;
        let mut i = 0;
        while i < 512 {
            // SAFETY: the kernel terminates the vector with an AT_NULL pair, and the
            // walk stops there.
            let (key, value) = unsafe { (*aux.add(i), *aux.add(i + 1)) };
            if key == env::AT_NULL {
                found_null = true;
                break;
            }
            if key == env::AT_PAGESZ {
                pagesz = value;
            }
            i += 2;
        }
        expect(found_null, "auxv has an AT_NULL terminator");
        expect(pagesz > 0, "auxv reports a page size");
        expect(env::auxv(env::AT_PAGESZ) == Some(pagesz), "auxv finds the page size entry");
        expect(env::auxv(env::AT_RANDOM).is_some_and(|p| p != 0), "auxv finds AT_RANDOM");
        expect(env::auxv(env::AT_NULL).is_none(), "auxv does not report the terminator");
        expect(env::auxv(0x7fff_0000).is_none(), "auxv of an unknown key is None");
    }
}

fn syscalls() {
    expect(process::getpid() > 0, "getpid returns a positive pid");
    expect(fd::write(fd::STDOUT, b"") == Ok(0), "write of zero bytes returns 0");
    expect(is_err(fd::write(-1, b"x"), Errno::EBADF), "write to a bad fd fails with EBADF");
    expect(is_err(fd::write_all(-1, b"x"), Errno::EBADF), "write_all to a bad fd fails with EBADF");
    expect(fd::write_all(-1, b"") == Ok(()), "write_all of nothing does not call write");

    expect(syscall_failed(-1), "-1 is a syscall error");
    expect(syscall_failed(-4095), "-4095 is a syscall error");
    expect(!syscall_failed(-4096), "-4096 is not a syscall error");
    expect(!syscall_failed(-123456), "a large negative value is not an error");
    expect(!syscall_failed(0), "0 is not a syscall error");
    expect(!syscall_failed(42), "a positive value is not a syscall error");
    expect(check(-1) == Err(Errno::EPERM), "check turns -1 into EPERM");
    expect(check(-4095) == Err(Errno(4095)), "check turns -4095 into errno 4095");
    expect(check(-4096) == Ok(-4096isize as usize), "check passes -4096 through as a value");
    expect(check(0) == Ok(0) && check(42) == Ok(42), "check passes results through");

    // SAFETY: an unknown syscall number does nothing but return -ENOSYS.
    let unknown = unsafe { arch::syscall6(999_999, 0, 0, 0, 0, 0, 0) };
    expect(unknown == -(Errno::ENOSYS.raw() as isize), "an unknown syscall returns -ENOSYS");
    // SAFETY: lseek takes three integers; -1 is not an open descriptor.
    let bad = unsafe { arch::syscall3(arch::SYS_LSEEK, usize::MAX, 0, 0) };
    expect(check(bad) == Err(Errno::EBADF), "a raw syscall reports its error as -errno");

    expect(Errno::ENOENT.raw() == 2 && Errno::EWOULDBLOCK == Errno::EAGAIN, "errno values");
    expect(Errno::ENOENT.name() == Some("ENOENT"), "an errno has its symbolic name");
    expect(Errno(4000).name().is_none() && Errno(4000).description().is_none(), "unknown errno");
}

fn memcpy(dest: &mut [u8], src: &[u8], n: usize) -> *mut c_void {
    assert!(n <= dest.len() && n <= src.len());
    // SAFETY: both slices hold at least `n` bytes and cannot overlap (one is
    // borrowed mutably).
    unsafe { mem::memcpy(black_box(dest.as_mut_ptr().cast()), black_box(src.as_ptr().cast()), n) }
}

fn memset(dest: &mut [u8], value: i32, n: usize) -> *mut c_void {
    assert!(n <= dest.len());
    // SAFETY: the slice holds at least `n` bytes.
    unsafe { mem::memset(black_box(dest.as_mut_ptr().cast()), value, n) }
}

fn memcmp(a: &[u8], b: &[u8], n: usize) -> i32 {
    assert!(n <= a.len() && n <= b.len());
    // SAFETY: both slices hold at least `n` bytes.
    unsafe { mem::memcmp(black_box(a.as_ptr().cast()), black_box(b.as_ptr().cast()), n) }
}

fn bcmp(a: &[u8], b: &[u8], n: usize) -> i32 {
    assert!(n <= a.len() && n <= b.len());
    // SAFETY: both slices hold at least `n` bytes.
    unsafe { mem::bcmp(black_box(a.as_ptr().cast()), black_box(b.as_ptr().cast()), n) }
}

/// `memmove` of `n` bytes inside `buf`, from offset `from` to offset `to`.
fn memmove_within(buf: &mut [u8], to: usize, from: usize, n: usize) -> *mut c_void {
    assert!(to + n <= buf.len() && from + n <= buf.len());
    let base = black_box(buf.as_mut_ptr());
    // SAFETY: both ranges lie inside `buf`; memmove allows them to overlap.
    unsafe { mem::memmove(base.add(to).cast(), base.add(from).cast(), n) }
}

fn strlen(s: &[u8]) -> usize {
    assert!(s.contains(&0));
    // SAFETY: the slice contains a terminator.
    unsafe { mem::strlen(black_box(s.as_ptr().cast())) }
}

/// Every overlap of two ranges in a 64-byte buffer, checked against a copy made
/// through a second buffer.
fn memmove_overlaps() {
    let mut ok = true;
    let mut returned = true;

    for n in [0usize, 1, 2, 7, 8, 9, 15, 16, 17, 31, 32, 33] {
        for from in 0..=(64 - n).min(20) {
            for to in 0..=(64 - n).min(20) {
                let mut buf = [0u8; 64];
                let mut want = [0u8; 64];
                let mut moved = [0u8; 64];
                for (i, byte) in buf.iter_mut().enumerate() {
                    *byte = (i as u8).wrapping_mul(7).wrapping_add(3);
                }
                want.copy_from_slice(&buf);
                moved[..n].copy_from_slice(&buf[from..from + n]);
                want[to..to + n].copy_from_slice(&moved[..n]);

                let dest = buf.as_mut_ptr().wrapping_add(to).cast::<c_void>();
                returned &= memmove_within(&mut buf, to, from, n) == dest;
                ok &= buf == want;
            }
        }
    }
    expect(ok, "memmove copies every overlapping range correctly");
    expect(returned, "memmove returns dest for every overlap");
}

fn memory() {
    let src = *b"abcdefg\0";
    let mut dst = [0u8; 8];
    let mut ov = *b"abcdefg\0";

    let dst_ptr = dst.as_mut_ptr().cast::<c_void>();
    expect(memcpy(&mut dst, &src, 8) == dst_ptr, "memcpy returns dest");
    expect(memcmp(&dst, &src, 8) == 0, "memcpy copied every byte");
    expect(memset(&mut dst, i32::from(b'z'), 4) == dst_ptr, "memset returns dest");
    expect(
        dst[0] == b'z' && dst[3] == b'z' && dst[4] == b'e',
        "memset wrote exactly the requested range",
    );
    expect(memcmp(b"abc", b"abd", 3) < 0, "memcmp orders a smaller byte first");
    expect(memcmp(b"abc", b"abc", 3) == 0, "memcmp equal buffers");
    expect(memcmp(b"abd", b"abc", 3) > 0, "memcmp orders a larger byte first");
    expect(memcmp(b"abcX", b"abcY", 3) == 0, "memcmp stops at count");
    expect(memcmp(b"abcX", b"abcY", 4) != 0, "memcmp compares the last byte");
    expect(memcmp(b"a\0b", b"a\0c", 3) < 0, "memcmp handles embedded NUL bytes");
    expect(
        memcmp(b"\x80", b"\x7f", 1) > 0 && memcmp(b"\x00", b"\xff", 1) < 0,
        "memcmp compares bytes as unsigned values",
    );
    expect(memcmp(b"Xbc", b"Ybc", 3) < 0, "memcmp finds a difference in the first byte");
    expect(bcmp(b"abc", b"abc", 3) == 0 && bcmp(b"abc", b"abd", 3) != 0, "bcmp equal and unequal");
    expect(bcmp(b"abc", b"xyz", 0) == 0, "bcmp with count 0 is equal");

    let ov_ptr = ov.as_mut_ptr().wrapping_add(2).cast::<c_void>();
    expect(memmove_within(&mut ov, 2, 0, 5) == ov_ptr, "memmove returns dest");
    expect(&ov == b"ababcde\0", "memmove forwards overlap");
    memmove_within(&mut ov, 0, 2, 5);
    expect(&ov == b"abcdede\0", "memmove backwards overlap");
    memmove_overlaps();

    memset(&mut dst, 0, 8);
    expect(dst.iter().all(|&byte| byte == 0), "memset zeroed the whole buffer");
    memset(&mut dst, 0x1ff, 8);
    expect(dst.iter().all(|&byte| byte == 0xff), "memset uses the low byte of its value");

    // Zero-length calls must not touch the buffer.
    memcpy(&mut dst, b"abcdefg\0", 8);
    expect(
        memcpy(&mut dst, b"ZZZ", 0) == dst_ptr && dst[0] == b'a',
        "memcpy with count 0 changes nothing",
    );
    // SAFETY: a zero-length move reads and writes nothing.
    let moved = unsafe { mem::memmove(dst_ptr, b"ZZZ".as_ptr().cast(), black_box(0)) };
    expect(moved == dst_ptr && dst[0] == b'a', "memmove with count 0 changes nothing");
    expect(
        memset(&mut dst, i32::from(b'q'), 0) == dst_ptr && dst[0] == b'a',
        "memset with count 0 changes nothing",
    );
    expect(memcmp(&dst, b"ZZZ", 0) == 0, "memcmp with count 0 is equal");

    expect(strlen(b"\0") == 0, "strlen of an empty string");
    expect(strlen(b"abc\0def\0") == 3, "strlen stops at the first NUL");
    let mut long = [b'x'; 5001];
    long[5000] = 0;
    expect(strlen(&long) == 5000, "strlen of a long string");

    // The same functions as the compiler calls them, for copies too large to inline.
    let mut big = [0u8; 3000];
    let mut copy = [0u8; 3000];
    for (i, byte) in big.iter_mut().enumerate() {
        *byte = (i % 251) as u8;
    }
    black_box(&mut copy).copy_from_slice(black_box(&big));
    expect(copy == big, "a slice copy and comparison through the compiler's calls");
    black_box(&mut copy).copy_within(0..2990, 10);
    expect(copy[..10] == big[..10] && copy[10..] == big[..2990], "copy_within moves upwards");
    black_box(&mut copy).fill(0xa5);
    expect(copy.iter().all(|&byte| byte == 0xa5), "fill sets every byte");
}

/// Fills `n` bytes at `p` with 0, 1, 2, ... (wrapping).
///
/// # Safety
///
/// `p` must be writable for `n` bytes.
unsafe fn fill_pattern(p: *mut u8, n: usize) {
    for i in 0..n {
        // SAFETY: the caller guarantees `n` writable bytes.
        unsafe { p.add(i).write(i as u8) };
    }
}

/// True when the `n` bytes at `p` still hold the pattern of [`fill_pattern`].
///
/// # Safety
///
/// `p` must be readable for `n` bytes.
unsafe fn holds_pattern(p: *const u8, n: usize) -> bool {
    // SAFETY: the caller guarantees `n` readable bytes.
    (0..n).all(|i| unsafe { p.add(i).read() } == i as u8)
}

fn aligned(p: *mut u8) -> bool {
    (p as usize) & 15 == 0
}

/// The raw allocator: `heap::malloc`, `calloc`, `realloc` and `free`.
fn raw_allocator() {
    // SAFETY: every pointer passed to free/realloc below came from this allocator and
    // is live; every access stays inside the size that was requested for it.
    unsafe {
        // Splitting a fresh chunk must leave the next payload 96 bytes further on.
        let p = heap::malloc(64);
        let q = heap::malloc(64);
        expect(!p.is_null() && !q.is_null(), "malloc two small blocks");
        if !p.is_null() && !q.is_null() {
            #[cfg(not(slop_malloc_debug))]
            expect(q == p.add(96), "split leaves adjacent payloads");
            expect(aligned(q), "split keeps 16-byte alignment");
        }
        heap::free(p);
        heap::free(q);

        // A blocker after the block forces realloc through malloc + copy + free.
        let p = heap::malloc(64);
        let blocker = heap::malloc(64);
        expect(!p.is_null() && !blocker.is_null(), "malloc for forced realloc move");
        if !p.is_null() && !blocker.is_null() {
            fill_pattern(p, 64);
            let q = heap::realloc(p, 4096);
            expect(!q.is_null() && q != p, "realloc moves when the neighbour is used");
            if !q.is_null() {
                expect(holds_pattern(q, 64), "moving realloc preserves the old bytes");
                heap::free(q);
            } else {
                heap::free(p);
            }
            heap::free(blocker);
        }

        // Shrinking a block splits off a free block right behind it, and the block can
        // then grow back into that neighbour without moving.
        let p = heap::malloc(8192);
        expect(!p.is_null(), "malloc for realloc in place");
        if !p.is_null() {
            fill_pattern(p, 64);
            let small = heap::realloc(p, 64);
            expect(small == p, "realloc shrinks a large block in place");
            let q = heap::realloc(p, 2048);
            expect(q == p, "realloc grows into the free block behind it");
            if !q.is_null() {
                expect(holds_pattern(q, 64), "growing realloc preserves the old bytes");
                fill_pattern(q, 2048);
                expect(holds_pattern(q, 2048), "the grown block is usable to its new size");
                heap::free(q);
            } else {
                heap::free(p);
            }
        }

        // Odd sizes split at 16-byte boundaries.
        let p = heap::malloc(64);
        let q = heap::malloc(17);
        let r = heap::malloc(33);
        let blocker = heap::malloc(49);
        expect(
            !p.is_null() && !q.is_null() && !r.is_null() && !blocker.is_null(),
            "malloc odd sizes",
        );
        expect(aligned(p), "odd sizes: first aligned");
        expect(aligned(q), "odd sizes: second aligned");
        expect(aligned(r), "odd sizes: third aligned");
        expect(aligned(blocker), "odd sizes: fourth aligned");
        if !q.is_null() && !r.is_null() {
            core::ptr::write_bytes(q, 0x11, 17);
            core::ptr::write_bytes(r, 0x22, 33);
            expect(
                (0..17).all(|i| q.add(i).read() == 0x11) && (0..33).all(|i| r.add(i).read() == 0x22),
                "odd-sized neighbours do not overlap",
            );
        }
        heap::free(p);
        heap::free(q);
        heap::free(r);
        heap::free(blocker);

        // Shrinking in place must keep the pointer and the first bytes.
        let p = heap::malloc(4096);
        expect(!p.is_null(), "malloc for realloc shrink");
        if !p.is_null() {
            fill_pattern(p, 32);
            let q = heap::realloc(p, 32);
            expect(q == p, "realloc shrinks in place");
            if !q.is_null() {
                expect(holds_pattern(q, 32), "shrinking realloc preserves the bytes");
                heap::free(q);
            }
        }

        let p = heap::malloc(64);
        expect(!p.is_null(), "malloc returns memory");
        if !p.is_null() {
            expect(aligned(p), "malloc is 16-byte aligned");
            fill_pattern(p, 64);
            heap::free(p);
        }
        heap::free(core::ptr::null_mut());
        expect(heap::malloc(0).is_null(), "malloc(0) returns null");

        let p = heap::calloc(16, 8);
        expect(!p.is_null(), "calloc returns memory");
        if !p.is_null() {
            expect((0..128).all(|i| p.add(i).read() == 0), "calloc zeroes the allocation");
            // Dirty the block so that the next calloc of this size has work to do.
            core::ptr::write_bytes(p, 0xee, 128);
            heap::free(p);
            let again = heap::calloc(8, 16);
            expect(
                !again.is_null() && (0..128).all(|i| again.add(i).read() == 0),
                "calloc zeroes a reused block",
            );
            heap::free(again);
        }
        expect(heap::calloc(0, 8).is_null() && heap::calloc(8, 0).is_null(), "calloc of nothing");

        expect(heap::malloc(usize::MAX).is_null(), "a SIZE_MAX malloc fails");
        // PTRDIFF_MAX: must not crash.
        expect(heap::malloc(usize::MAX / 2).is_null(), "a PTRDIFF_MAX malloc fails");
        expect(heap::malloc(usize::MAX - 4095).is_null(), "a near-SIZE_MAX malloc fails");
        expect(heap::malloc(0xFFFF_FFFF_FFFF_EFE0).is_null(), "a wrapping-size malloc fails");
        expect(heap::calloc(usize::MAX, 2).is_null(), "calloc overflow fails");
        // 4 * ((SIZE_MAX / 4) + 1) wraps to zero.
        expect(heap::calloc(4, usize::MAX / 4 + 1).is_null(), "calloc wrapping product fails");

        let p = heap::realloc(core::ptr::null_mut(), 16);
        expect(!p.is_null(), "realloc(null, n) allocates");
        heap::free(p);
        let p = heap::malloc(16);
        expect(!p.is_null(), "malloc for realloc(p, 0)");
        if !p.is_null() {
            expect(heap::realloc(p, 0).is_null(), "realloc(p, 0) returns null");
        }
        let p = heap::malloc(16);
        if !p.is_null() {
            fill_pattern(p, 16);
            expect(heap::realloc(p, usize::MAX - 8).is_null(), "an impossible realloc fails");
            expect(holds_pattern(p, 16), "a failed realloc leaves the block alone");
            heap::free(p);
        }

        // Two adjacent 4 KiB blocks, freed together, must satisfy a 6 KiB request.
        // The debug allocator deliberately does not coalesce, so this is default-only.
        #[cfg(not(slop_malloc_debug))]
        {
            let p = heap::malloc(4096);
            let q = heap::malloc(4096);
            expect(!p.is_null() && !q.is_null(), "malloc two large blocks");
            if !p.is_null() && !q.is_null() {
                heap::free(p);
                heap::free(q);
                let r = heap::malloc(6000);
                expect(r == p, "free coalesces adjacent blocks");
                heap::free(r);
            }
        }

        // Larger than the 64 KiB the arena grows by: the block gets its own extension.
        let p = heap::malloc(200 * 1024);
        expect(!p.is_null() && aligned(p), "malloc larger than a heap chunk");
        if !p.is_null() {
            core::ptr::write_bytes(p, 0x5a, 200 * 1024);
            expect(
                p.read() == 0x5a && p.add(200 * 1024 - 1).read() == 0x5a,
                "a large block is writable to its end",
            );
            heap::free(p);
        }

        // Run under a low RLIMIT_AS by the test script, so brk(2) really fails.
        if harness::malloc_limited() {
            let p = heap::malloc(64 * 1024 * 1024);
            expect(p.is_null(), "malloc fails when brk is limited");
            heap::free(p);
        }
    }
}

#[repr(align(64))]
#[derive(Copy, Clone, PartialEq)]
struct Aligned64([u8; 64]);

/// The same allocator behind `alloc`: `Box`, `Vec` and `String`, including the
/// alignments above 16 that the raw functions do not serve directly.
fn global_allocator() {
    let boxed = Box::new(Aligned64([7; 64]));
    expect((&raw const *boxed as usize).is_multiple_of(64), "a Box of an over-aligned type is aligned");
    expect(boxed.0 == [7; 64], "an over-aligned Box holds its value");

    // Growing a Vec of over-aligned elements moves it through the aligned realloc.
    let mut wide: Vec<Aligned64> = Vec::new();
    let mut ok = true;
    for i in 0..40u8 {
        wide.push(Aligned64([i; 64]));
        ok &= (wide.as_ptr() as usize).is_multiple_of(64);
    }
    ok &= wide.iter().enumerate().all(|(i, item)| item.0 == [i as u8; 64]);
    expect(ok, "a growing Vec of over-aligned elements stays aligned and keeps its contents");
    wide.truncate(3);
    wide.shrink_to_fit();
    expect(
        (wide.as_ptr() as usize).is_multiple_of(64) && wide[2].0 == [2; 64],
        "shrinking an over-aligned Vec keeps its contents",
    );
    drop(wide);
    drop(boxed);

    let mut bytes: Vec<u8> = Vec::new();
    for i in 0..100_000u32 {
        bytes.push(i as u8);
    }
    expect(
        bytes.len() == 100_000 && bytes.iter().enumerate().all(|(i, &b)| b == i as u8),
        "a Vec grown one byte at a time keeps its contents",
    );
    drop(bytes);

    let text = alloc::format!("{}-{}", 42, "x");
    expect(text == "42-x", "format! builds a String on the heap");

    let mut none: Vec<u8> = Vec::new();
    expect(none.try_reserve(usize::MAX / 4).is_err(), "try_reserve of an impossible size fails");
    if harness::malloc_limited() {
        expect(
            none.try_reserve(64 * 1024 * 1024).is_err(),
            "try_reserve fails when brk is limited",
        );
    }
    expect(none.try_reserve(16).is_ok() && none.capacity() >= 16, "try_reserve after a failure");
}

pub fn run() {
    initial_stack();
    syscalls();
    memory();
    raw_allocator();
    global_allocator();
}
