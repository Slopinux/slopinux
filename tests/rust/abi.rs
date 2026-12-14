//! Compare the actual C and Rust layouts, not a copy of the expected numbers.
use core::mem::{align_of, offset_of, size_of};
use sloplibc::{ffi, net, outln};

extern "C" {
    fn rust_abi_value(index: usize) -> usize;
    fn rust_tls_byte() -> *mut u8;
    fn rust_tls_read() -> u8;
    fn rust_errno_exchange(next: ffi::c_int) -> ffi::c_int;
    fn rust_test_worker(
        run: extern "C" fn(*mut ffi::c_void) -> *mut ffi::c_void,
        arg: *mut ffi::c_void,
    ) -> *mut ffi::c_void;
}

extern "C" fn worker(token: *mut ffi::c_void) -> *mut ffi::c_void {
    // SAFETY: -1 is deliberately invalid and cannot close a shared descriptor.
    if ffi::errno() == 0 && unsafe { ffi::close(-1) } == -1 && ffi::errno() == ffi::EBADF {
        return token;
    }
    core::ptr::null_mut()
}

pub fn check_worker() -> bool {
    let mut token = 0u8;
    let arg = core::ptr::from_mut(&mut token).cast();
    // SAFETY: only this thread touches its errno. The non-allocating callback
    // echoes the opaque pointer without dereferencing it and joins before return.
    unsafe {
        ffi::set_errno(ffi::EIO);
        rust_test_worker(worker, arg) == arg && ffi::errno() == ffi::EIO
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
    compare!(ffi::AT_PAGESZ as usize);
    compare!(ffi::PROT_NONE as usize);
    compare!(ffi::PROT_READ as usize);
    compare!(ffi::PROT_WRITE as usize);
    compare!(ffi::MAP_PRIVATE as usize);
    compare!(ffi::MAP_ANONYMOUS as usize);
    // SAFETY: a past-the-end query returns the sentinel, never reads past the table.
    unsafe { rust_abi_value(index) == usize::MAX }
}
