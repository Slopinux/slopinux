//! Compare the actual C and Rust layouts, not a copy of the expected numbers.
use alloc::boxed::Box;
use alloc::vec::Vec;
use core::mem::{align_of, offset_of, size_of};
use core::sync::atomic::{AtomicUsize, Ordering};
use sloplibc::{ffi, net, outln};

extern "C" {
    fn rust_abi_value(index: usize) -> usize;
    fn rust_tls_byte() -> *mut u8;
    fn rust_tls_read() -> u8;
    fn rust_errno_exchange(next: ffi::c_int) -> ffi::c_int;
}

unsafe fn rust_test_worker(
    run: unsafe extern "C" fn(*mut ffi::c_void) -> *mut ffi::c_void,
    parent: unsafe extern "C" fn(*mut ffi::c_void) -> *mut ffi::c_void,
    arg: *mut ffi::c_void,
) -> *mut ffi::c_void {
    let mut id = 0;
    let mut result = core::ptr::null_mut();
    // SAFETY: callers supply callbacks that can share arg until join.
    // A failed join cannot return while a worker may still borrow arg.
    unsafe {
        if ffi::pthread_create(&mut id, core::ptr::null(), run, arg) != 0 {
            return core::ptr::null_mut();
        }
        let local = parent(arg);
        if ffi::pthread_join(id, &mut result) != 0 {
            ffi::_exit(1);
        }
        if local == arg { result } else { core::ptr::null_mut() }
    }
}

fn grow_vectors(ready: &AtomicUsize, tag: usize) -> bool {
    let mut values = Vec::with_capacity(1);
    values.push(tag);
    ready.fetch_add(1, Ordering::AcqRel);
    while ready.load(Ordering::Acquire) < 2 {
        core::hint::spin_loop();
    }
    for i in 1..4096 {
        values.push(i ^ tag);
    }
    values.iter().enumerate().all(|(i, v)| *v == (i ^ tag))
}

unsafe extern "C" fn parent(token: *mut ffi::c_void) -> *mut ffi::c_void {
    // SAFETY: check_worker passes a shared AtomicUsize alive through join.
    let ready = unsafe { &*token.cast::<AtomicUsize>() };
    if grow_vectors(ready, 17) { token } else { core::ptr::null_mut() }
}

unsafe extern "C" fn worker(token: *mut ffi::c_void) -> *mut ffi::c_void {
    // SAFETY: check_worker passes a shared AtomicUsize alive through join.
    let ready = unsafe { &*token.cast::<AtomicUsize>() };
    let ok = grow_vectors(ready, 42);
    // SAFETY: -1 is deliberately invalid and cannot close a shared descriptor.
    if ok && ffi::errno() == 0 && unsafe { ffi::close(-1) } == -1 && ffi::errno() == ffi::EBADF {
        return token;
    }
    core::ptr::null_mut()
}

pub fn check_worker() -> bool {
    let token = AtomicUsize::new(0);
    let arg = core::ptr::from_ref(&token).cast_mut().cast();
    // SAFETY: the two callbacks share only an atomic and finish before return.
    // Each callback uses its own errno slot.
    unsafe {
        ffi::set_errno(ffi::EIO);
        rust_test_worker(worker, parent, arg) == arg && ffi::errno() == ffi::EIO
    }
}

unsafe extern "C" fn write_env(arg: *mut ffi::c_void) -> *mut ffi::c_void {
    for i in 0..256 {
        let value = if i % 2 == 0 { c"alpha" } else { c"longer-value" };
        // SAFETY: static C strings; no direct traversal of environ during writes.
        if unsafe { ffi::setenv(c"SLOP_RUST_ENV".as_ptr(), value.as_ptr(), 1) } != 0 {
            return core::ptr::null_mut();
        }
    }
    arg
}

unsafe extern "C" fn read_env(arg: *mut ffi::c_void) -> *mut ffi::c_void {
    for _ in 0..256 {
        // SAFETY: the name is NUL-terminated. Consume the pinned result
        // before this thread calls getenv again.
        unsafe {
            let p = ffi::getenv(c"SLOP_RUST_ENV".as_ptr());
            if p.is_null()
                || !matches!(core::ffi::CStr::from_ptr(p).to_bytes(), b"alpha" | b"longer-value")
            {
                return core::ptr::null_mut();
            }
        }
    }
    arg
}

pub fn check_env() -> bool {
    let mut token = 0u8;
    let arg = core::ptr::from_mut(&mut token).cast();
    let name = c"SLOP_RUST_ENV".as_ptr();
    // SAFETY: the callbacks only echo the token and finish before it expires.
    // All environment operations use the locked libc entry points.
    unsafe {
        if ffi::setenv(name, c"alpha".as_ptr(), 1) != 0 {
            return false;
        }
        let ok = rust_test_worker(write_env, read_env, arg) == arg;
        ffi::unsetenv(name) == 0 && ffi::getenv(name).is_null() && ok
    }
}

static TLS_DROPS: AtomicUsize = AtomicUsize::new(0);

struct PerThread(Vec<usize>);

impl Drop for PerThread {
    fn drop(&mut self) {
        if self.0.len() == 1024 && self.0.iter().copied().eq(0..1024) {
            TLS_DROPS.fetch_add(1, Ordering::Release);
        }
    }
}

unsafe extern "C" fn drop_thread_data(arg: *mut ffi::c_void) {
    // SAFETY: the successful registration transferred this Box exactly once.
    unsafe { drop(Box::from_raw(arg.cast::<PerThread>())) };
}

unsafe extern "C" fn register_data(arg: *mut ffi::c_void) -> *mut ffi::c_void {
    let data = Box::into_raw(Box::new(PerThread((0..1024).collect())));
    // SAFETY: the allocation lives until the callback or the failure branch.
    unsafe {
        if ffi::__cxa_thread_atexit_impl(drop_thread_data, data.cast(), core::ptr::null_mut()) != 0 {
            drop(Box::from_raw(data));
            return core::ptr::null_mut();
        }
        arg.cast::<ffi::pthread_t>().write(ffi::pthread_self());
    }
    arg
}

pub fn check_thread_cleanup() -> bool {
    let mut attr = core::mem::MaybeUninit::<ffi::pthread_attr_t>::uninit();
    // SAFETY: one worker exclusively writes seen, then join publishes it.
    // The test checks the static destructor ABI directly, without libstd.
    unsafe {
        if ffi::pthread_attr_init(attr.as_mut_ptr()) != 0 {
            return false;
        }
        let mut attr = attr.assume_init();
        let mut ok = ffi::pthread_attr_setstacksize(&mut attr, 256 * 1024) == 0;
        for expected in 1..=64 {
            let mut id = 0;
            let mut seen: ffi::pthread_t = 0;
            let arg = core::ptr::from_mut(&mut seen).cast();
            let mut result = core::ptr::null_mut();
            if ffi::pthread_create(&mut id, &attr, register_data, arg) != 0 {
                ok = false;
                break;
            }
            if ffi::pthread_join(id, &mut result) != 0 {
                ffi::_exit(1);
            }
            ok &= result == arg && ffi::pthread_equal(seen, id) != 0
                && ffi::pthread_equal(id, ffi::pthread_self()) == 0
                && TLS_DROPS.load(Ordering::Acquire) == expected;
        }
        ffi::pthread_attr_destroy(&mut attr) == 0 && ok
    }
}

static KEY_DROPS: AtomicUsize = AtomicUsize::new(0);

unsafe extern "C" fn destroy_box(value: *mut ffi::c_void) {
    // SAFETY: this key only stores the Box transferred by bind_box. The
    // runtime clears the binding before invoking us and we do not rebind.
    let owned = unsafe { Box::from_raw(value.cast::<usize>()) };
    if *owned == 42 {
        KEY_DROPS.fetch_add(1, Ordering::Release);
    }
}

unsafe extern "C" fn bind_box(arg: *mut ffi::c_void) -> *mut ffi::c_void {
    // SAFETY: check_key keeps this initialized key alive until after join.
    let key = unsafe { arg.cast::<ffi::pthread_key_t>().read() };
    let value = Box::into_raw(Box::new(42usize));
    // SAFETY: on success the registered destructor owns value until worker exit.
    if unsafe { ffi::pthread_setspecific(key, value.cast()) } != 0 {
        // SAFETY: no binding was made, so we still own the allocation.
        unsafe { drop(Box::from_raw(value)) };
        return core::ptr::null_mut();
    }
    arg
}

unsafe extern "C" fn unbound_parent(arg: *mut ffi::c_void) -> *mut ffi::c_void {
    // SAFETY: the creator owns this live key throughout the call.
    let key = unsafe { arg.cast::<ffi::pthread_key_t>().read() };
    // SAFETY: query only; no dereference of the returned value.
    if unsafe { ffi::pthread_getspecific(key) }.is_null() { arg } else { core::ptr::null_mut() }
}

pub fn check_key() -> bool {
    let mut key = 0;
    // SAFETY: both callbacks only read the key and the worker joins before
    // deletion. The Box destructor has the C ABI and never unwinds.
    unsafe {
        if ffi::pthread_key_create(&mut key, Some(destroy_box)) != 0 {
            return false;
        }
        let arg = core::ptr::from_ref(&key).cast_mut().cast();
        let ok = rust_test_worker(bind_box, unbound_parent, arg) == arg;
        ffi::pthread_key_delete(key) == 0 && ok && KEY_DROPS.load(Ordering::Acquire) == 1
    }
}

pub fn check_tls() -> bool {
    // SAFETY: the C accessor returns this thread's writable byte. The pointer
    // never escapes the thread; no Rust reference aliases the C reads. The
    // errno exchange runs synchronously with exclusive access to this slot.
    unsafe {
        let byte = rust_tls_byte();
        if byte.is_null() || rust_tls_read() != 0 {
            return false;
        }
        byte.write_volatile(0xa5);
        ffi::set_errno(ffi::EIO);
        let previous = rust_errno_exchange(ffi::EINVAL);
        previous == ffi::EIO
            && ffi::errno() == ffi::EINVAL
            && rust_tls_read() == 0xa5
            && rust_tls_byte() == byte
    }
}

pub fn check_unix() -> bool {
    let mut fds = [-1; 2];
    let mut data = [0u8; 8];
    let input = ffi::Iovec { iov_base: data.as_mut_ptr().cast(), iov_len: data.len() };
    let output = [b"ab", b"cd"].map(|s| ffi::Iovec {
        iov_base: s.as_ptr().cast_mut().cast(), iov_len: s.len(),
    });
    let hints = net::AddrInfo { ai_socktype: net::SOCK_STREAM, ..Default::default() };
    let mut list = core::ptr::null_mut();
    // SAFETY: all buffers live across the calls. Close the writer before
    // reading, and inspect only a matching address before releasing the list.
    unsafe {
        if ffi::pipe2(fds.as_mut_ptr(), ffi::O_CLOEXEC) != 0 {
            return false;
        }
        let mut ok = ffi::writev(fds[1], output.as_ptr(), 2) == 4;
        ok &= ffi::close(fds[1]) == 0;
        ok &= ffi::readv(fds[0], &input, 1) == 4 && &data[..4] == b"abcd";
        ok &= ffi::close(fds[0]) == 0;
        if net::getaddrinfo(c"127.0.0.1".as_ptr(), core::ptr::null(), &hints, &mut list) != 0 {
            return false;
        }
        ok &= !list.is_null() && (*list).ai_family == net::AF_INET
            && (*list).ai_addrlen as usize == size_of::<net::SockaddrIn>()
            && !(*list).ai_addr.is_null()
            && (*(*list).ai_addr.cast::<net::SockaddrIn>()).sin_addr == [127, 0, 0, 1];
        net::freeaddrinfo(list);
        ok
    }
}

pub fn check() -> bool {
    let mut index = 0;
    macro_rules! compare {
        ($value:expr) => {{
            // SAFETY: the C probe checks the index and never takes a pointer.
            let c = unsafe { rust_abi_value(index) };
            let rust = $value;
            if c != rust {
                let _ = outln!("ABI {}: C={} Rust={}", stringify!($value), c, rust);
                return false;
            }
            index += 1;
        }};
    }
    macro_rules! layout {
        ($ty:ty $(, $field:ident)*) => {{
            compare!(size_of::<$ty>());
            compare!(align_of::<$ty>());
            $(compare!(offset_of!($ty, $field));)*
        }};
    }

    layout!(ffi::c_char);
    layout!(ffi::c_int);
    layout!(ffi::c_uint);
    layout!(ffi::c_ulong);
    layout!(*mut ffi::c_void);
    layout!(ffi::size_t);
    layout!(ffi::ssize_t);
    layout!(ffi::pid_t);
    layout!(ffi::off_t);
    layout!(net::socklen_t);
    layout!(ffi::pthread_key_t);
    layout!(ffi::pthread_t);
    layout!(ffi::pthread_attr_t, stack_size, guard_size, detach_state, stack_addr);
    layout!(ffi::Iovec, iov_base, iov_len);
    layout!(ffi::SignalStack, ss_sp, ss_flags, ss_size);
    layout!(ffi::SigInfo, si_signo, si_errno, si_code, si_addr);
    layout!(net::AddrInfo, ai_flags, ai_family, ai_socktype, ai_protocol, ai_addrlen,
            ai_addr, ai_canonname, ai_next);
    layout!(ffi::Timespec, tv_sec, tv_nsec);
    layout!(ffi::Stat, st_dev, st_ino, st_nlink, st_mode, st_uid, st_gid, slop_pad0,
            st_rdev, st_size, st_blksize, st_blocks, st_atim, st_mtim, st_ctim, slop_reserved);
    layout!(ffi::Dirent, d_ino, d_off, d_reclen, d_type, d_name);
    layout!(ffi::Statfs, f_type, f_bsize, f_blocks, f_bfree, f_bavail, f_files,
            f_ffree, f_fsid, f_namelen, f_frsize, f_flags, f_spare);
    layout!(ffi::Winsize, ws_row, ws_col, ws_xpixel, ws_ypixel);
    layout!(ffi::Pollfd, fd, events, revents);
    layout!(net::Pollfd, fd, events, revents);
    layout!(ffi::SigSet, bits);
    layout!(ffi::SigAction, sa_handler, sa_mask, sa_flags);
    layout!(ffi::Rlimit, rlim_cur, rlim_max);
    layout!(ffi::CapHeader, version, pid);
    layout!(ffi::CapData, effective, permitted, inheritable);
    layout!(net::SockaddrIn, sin_family, sin_port, sin_addr, sin_zero);
    layout!(net::SockaddrIn6, sin6_family, sin6_port, sin6_flowinfo, sin6_addr, sin6_scope_id);
    layout!(net::SlopAddr, family, bytes);
    layout!(net::SlopResolveConfig, hosts_path, resolv_path, port);
    layout!(net::SlopResolveResult, count, canonical, error);
    layout!(net::SlopResolveBuffer, message);
    layout!(ffi::Sha256Ctx, state, bit_length, block, used);
    compare!(ffi::AT_PAGESZ as usize);
    compare!(ffi::PROT_NONE as usize);
    compare!(ffi::PROT_READ as usize);
    compare!(ffi::PROT_WRITE as usize);
    compare!(ffi::MAP_PRIVATE as usize);
    compare!(ffi::MAP_ANONYMOUS as usize);
    // SAFETY: a past-the-end query returns the sentinel, never reads past the table.
    unsafe { rust_abi_value(index) == usize::MAX }
}
