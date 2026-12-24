//! Checked directory-relative I/O for SPAM. No-follow paths and bounded regular
//! files; state directories must be owned by this uid and private. Same-uid hostile
//! concurrent mutation is outside this single-user state-directory boundary.
use alloc::{
    ffi::CString,
    format,
    string::{String, ToString},
    vec::Vec,
};
use core::ffi::CStr;
use sloplibc::{ffi, io::write_all};

#[derive(Debug)]
pub enum Error {
    Io(i32),
    Invalid(&'static str),
    Dirty(String),
    Missing(String),
    Conflict(String),
    Dependency(String),
    Busy,
    /// A bare NAME names several installed versions (Stage 8 #7).
    Ambiguous(String),
    /// The operation would move or remove a pinned version (Stage 8 #7).
    Pinned(String),
    Package(crate::package::Error),
    CommitUncertain(i32),
    /// A profile that already exists (Stage 8 #8).
    Exists(String),
    /// The caller lacks the privilege for the selected scope; spam never escalates.
    Permission(String),
    /// A destructive operation needs an explicit `--yes`.
    Confirm(String),
    /// A state directory from a development build before profiles (D-093).
    OldLayout(String),
    /// The generation is committed but updating ~/.local/bin failed (errno).
    LinksIncomplete(i32),
    /// The ~/.local/bin link record cannot be used or written (message).
    Links(String),
    /// ~/.local/bin cannot hold SPAM's links (the reason, or the full refusal).
    LinkDirectory(String),
    /// `spam build` or `spam package` refused a recipe, a source, the build's
    /// result or its environment (the complete message, D-133).
    Build(String),
    /// A store object could not be reused (the complete message naming the
    /// object, package and recovery; issue #181).
    Store(String),
    /// A repository operation failed (Stage 8 #9 part 2, D-114): the CLI error
    /// code (`repository`, `unavailable`, `untrusted`, `fetch`, `unsupported`,
    /// `exists`, `not-found`, `invalid`; `ca` for a `--ca` file that cannot be
    /// used, D-120) and the message.
    Repo(&'static str, String),
    /// A state `spam history` does not list or cannot reach (Stage 8 #12, D-131).
    NoState(String),
    /// A damaged history, or `clean`'s generations directory above the shared
    /// reader's bound (code `invalid`; the message names the path, D-131).
    History(String),
    /// A directory holds more entries than SPAM reads (32,768); the string is
    /// the shown directory path. The CLI message names the directory and the
    /// limit and advises moving only entries spam did not create; callers add
    /// that nothing was changed only where that is true.
    TooManyEntries(String),
}
pub type Result<T> = core::result::Result<T, Error>;
/// unlinkat(2) flag: remove a directory instead of a file (Linux value).
const AT_REMOVEDIR: i32 = 0x200;
impl From<crate::package::Error> for Error {
    fn from(e: crate::package::Error) -> Self {
        Self::Package(e)
    }
}
/// Linux errno values (sloplibc/include/errno.h) SPAM tells apart.
pub const ENXIO: i32 = 6;
pub const EACCES: i32 = 13;
pub const ENOTDIR: i32 = 20;
pub const EISDIR: i32 = 21;
pub const ENOSPC: i32 = 28;
pub const EROFS: i32 = 30;
pub const ELOOP: i32 = 40;
/// A short description of an errno value for messages (the number is added
/// by the caller where useful).
pub fn errno_text(n: i32) -> &'static str {
    match n {
        ffi::ENOENT => "no such file or directory",
        ffi::EIO => "an input/output error",
        ENXIO => "not a regular file (a socket or device)",
        ffi::ENOMEM => "out of memory",
        EACCES => "permission denied",
        ffi::EEXIST => "the file already exists",
        ENOTDIR => "a path component is not a directory",
        EISDIR => "it is a directory",
        ENOSPC => "no space left on the device",
        EROFS => "the file system is read-only",
        ELOOP => "a symbolic link where none is allowed",
        ffi::EAGAIN => "the resource is busy",
        _ => "a system call failed",
    }
}
pub fn cvt(n: i32) -> Result<i32> {
    if n < 0 {
        Err(Error::Io(ffi::errno()))
    } else {
        Ok(n)
    }
}
pub fn cstr(s: &str) -> Result<CString> {
    CString::new(s).map_err(|_| Error::Invalid("NUL in path"))
}
/// Stat one directory-relative path without following a final symlink.
pub fn lstat(root: &Fd, path: &str) -> Result<ffi::Stat> {
    let path = cstr(path)?;
    let mut st = core::mem::MaybeUninit::zeroed();
    // SAFETY: st has the C ABI size/alignment, and path is terminated.
    cvt(unsafe { ffi::fstatat(root.0, path.as_ptr(), st.as_mut_ptr(), 0x100) })?;
    // SAFETY: fstatat succeeded and initialised st.
    Ok(unsafe { st.assume_init() })
}
/// How a scope's state directories and files are protected (D-093). A user
/// scope is private to its owner; the system scope is owned by root, readable
/// and searchable by everyone and writable only by root.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Policy {
    Private,
    Shared,
}
impl Policy {
    pub fn dir_mode(self) -> u32 {
        match self {
            Self::Private => 0o700,
            Self::Shared => 0o755,
        }
    }
    pub fn file_mode(self) -> u32 {
        match self {
            Self::Private => 0o600,
            Self::Shared => 0o644,
        }
    }
    /// The uid that must own this scope's state: the caller for a private
    /// (user) scope, root for the shared system scope, also when an ordinary
    /// user reads it (D-093 answer I).
    pub fn owner(self) -> u32 {
        match self {
            Self::Private => uid(),
            Self::Shared => 0,
        }
    }
    /// A managed directory's exact permissions, including special bits.
    pub fn dir_ok(self, mode: u32) -> bool {
        mode & 0o7777 == self.dir_mode()
    }
}
pub fn uid() -> u32 {
    // SAFETY: geteuid takes no arguments.
    unsafe { ffi::geteuid() }
}
/// Whether the real and effective user and group ids are equal. spam is never
/// setuid or setgid (D-093 decision 7); a copy made so by mistake must refuse
/// to run instead of acting for another user with the caller's HOME, working
/// directory and arguments.
pub fn ids_match() -> bool {
    // SAFETY: getuid, geteuid, getgid and getegid take no arguments.
    unsafe { ffi::getuid() == ffi::geteuid() && ffi::getgid() == ffi::getegid() }
}
#[derive(Debug)]
pub struct Fd(pub i32);
impl Drop for Fd {
    fn drop(&mut self) {
        if self.0 >= 0 {
            // SAFETY: this wrapper owns this descriptor and closes it once.
            if unsafe { ffi::close(self.0) } != 0 {
                let error = ffi::errno();
                // Cleanup cannot replace an operation's primary error. Diagnose it.
                let _ = sloplibc::errln!("spam: close failed: errno {}", error);
            }
        }
    }
}
impl Fd {
    fn acl_size(&self, name: &CStr) -> Result<Option<usize>> {
        // SAFETY: NUL-terminated name; size zero queries only the length
        // on the same descriptor that will be read or written.
        let size = unsafe {
            ffi::fgetxattr(self.0, name.as_ptr(), core::ptr::null_mut(), 0)
        };
        if size >= 0 {
            return Ok(Some(size as usize));
        }
        match ffi::errno() {
            ffi::ENODATA | ffi::EOPNOTSUPP => Ok(None),
            n => Err(Error::Io(n)),
        }
    }

    /// Linux folds mode-only access ACLs into the mode. Refuse an extended
    /// ACL even when the current mask disables all named entries (#216).
    pub fn no_access_acl(&self) -> Result<()> {
        if self.acl_size(c"system.posix_acl_access")?.is_some() {
            return Err(Error::Invalid("private file or directory has an extended access ACL"));
        }
        Ok(())
    }

    pub fn check_lock_inheritance(&self) -> Result<()> {
        // Linux POSIX ACL xattr v2: 4-byte header, 8 bytes per entry.
        // Only owner/group/other fold into mode bits on the new lock.
        const MODE_ONLY: usize = 4 + 3 * 8;
        match self.acl_size(c"system.posix_acl_default")? {
            None | Some(MODE_ONLY) => Ok(()),
            Some(_) => Err(Error::Invalid("remove the extended default ACL from the state root before creating .lock")),
        }
    }

    pub fn private_file(&self, mode: u32) -> Result<()> {
        if !matches!(mode & 0o7777, 0o600 | 0o400) {
            return Err(Error::Invalid("private file must have mode 0600 or 0400 (chmod 600)"));
        }
        self.no_access_acl()
    }

    pub fn close(mut self) -> Result<()> {
        let fd = self.0;
        self.0 = -1;
        // SAFETY: ownership was removed from self so Drop will not close twice.
        cvt(unsafe { ffi::close(fd) }).map(|_| ())
    }
    pub fn stat(&self) -> Result<ffi::Stat> {
        let mut st = core::mem::MaybeUninit::zeroed();
        // SAFETY: st points to writable memory of the C stat ABI's size/alignment.
        cvt(unsafe { ffi::fstat(self.0, st.as_mut_ptr()) })?;
        // SAFETY: fstat succeeded and initialised the complete structure.
        Ok(unsafe { st.assume_init() })
    }
    pub fn sync(&self) -> Result<()> {
        // SAFETY: self owns an open descriptor.
        cvt(unsafe { ffi::fsync(self.0) }).map(|_| ())
    }
    pub fn mode(&self, mode: u32) -> Result<()> {
        // SAFETY: descriptor is open, requested mode is explicit permission bits.
        cvt(unsafe { ffi::fchmod(self.0, mode) }).map(|_| ())
    }
    pub fn open(&self, path: &str, flags: i32) -> Result<Self> {
        let path = cstr(path)?;
        // SAFETY: path is terminated; flags never create, so no mode is required.
        let fd = cvt(unsafe {
            ffi::openat(
                self.0,
                path.as_ptr(),
                flags | ffi::O_NOFOLLOW | ffi::O_CLOEXEC | ffi::O_NONBLOCK,
            )
        })?;
        Ok(Self(fd))
    }
    pub fn dir(&self, component: &str) -> Result<Self> {
        self.open(component, ffi::O_DIRECTORY)
    }
    pub fn mkdir(&self, component: &str) -> Result<Self> {
        self.mkdir_mode(component, 0o700)
    }
    /// Create a directory with exactly `mode` (set explicitly, so the umask
    /// cannot change it) and sync its parent.
    pub fn mkdir_mode(&self, component: &str, mode: u32) -> Result<Self> {
        let path = cstr(component)?;
        // SAFETY: path is terminated and parent is an open directory.
        cvt(unsafe { ffi::mkdirat(self.0, path.as_ptr(), 0o700) })?;
        let fd = self.dir(component)?;
        fd.mode(mode)?;
        self.sync()?;
        Ok(fd)
    }
    pub fn private_dir(&self, component: &str, create: bool) -> Result<Self> {
        self.managed_dir(component, create, Policy::Private)
    }
    /// Open (or create) a state directory owned by the caller whose permission
    /// bits satisfy `policy`.
    pub fn managed_dir(&self, component: &str, create: bool, policy: Policy) -> Result<Self> {
        let fd = match self.dir(component) {
            Ok(fd) => fd,
            Err(Error::Io(ffi::ENOENT)) if create => return self.mkdir_managed(component, policy),
            Err(e) => return Err(e),
        };
        fd.check_managed(policy)?;
        Ok(fd)
    }
    /// Exclusive creation for staging. chmod can mask inherited ACL entries
    /// without removing them. Reject them while the directory is still empty.
    pub fn mkdir_managed(&self, component: &str, policy: Policy) -> Result<Self> {
        let fd = self.mkdir_mode(component, policy.dir_mode())?;
        if let Err(e) = fd.check_managed(policy) {
            self.remove_dir(component)?;
            self.sync()?;
            return Err(e);
        }
        Ok(fd)
    }
    fn check_managed(&self, policy: Policy) -> Result<()> {
        let st = self.stat()?;
        if st.st_uid != policy.owner() || !policy.dir_ok(st.st_mode) {
            return Err(Error::Invalid(match policy {
                Policy::Private => "state directory must be private and owned by the caller",
                Policy::Shared => "system state directory must be owned by root with mode 0755",
            }));
        }
        if matches!(policy, Policy::Private) {
            self.no_access_acl()?;
        }
        Ok(())
    }
    pub fn write_new(&self, path: &str, bytes: &[u8]) -> Result<()> {
        self.write_new_mode(path, bytes, 0o600)
    }
    /// Publish only the complete, synced inode, even if killed during a write.
    /// No temporary directory entry can be swapped by another writer.
    pub fn publish_private(&self, name: &str, bytes: &[u8]) -> Result<()> {
        let fd = self.unnamed(bytes, 0o600)?;
        self.link_new(&fd, name)?;
        let closed = fd.close();
        self.sync().and(closed)
    }
    /// A complete, synced file with exactly `mode` and no name yet: closing the
    /// descriptor or a kill leaves nothing. `link_new` names it.
    pub fn unnamed(&self, bytes: &[u8], mode: u32) -> Result<Fd> {
        // SAFETY: valid directory, terminated path and explicit creation mode.
        let fd = Fd(cvt(unsafe {
            ffi::openat(self.0, c".".as_ptr(), ffi::O_TMPFILE | ffi::O_WRONLY | ffi::O_CLOEXEC, 0o600u32)
        })?);
        write_all(fd.0, bytes).map_err(|e| Error::Io(e.0))?;
        fd.mode(mode)?;
        fd.sync()?;
        Ok(fd)
    }
    /// Name an `unnamed` file; never replaces anything (EEXIST). The caller
    /// syncs this directory.
    pub fn link_new(&self, fd: &Fd, name: &str) -> Result<()> {
        let name = cstr(name)?;
        // SAFETY: fd stays open; both paths are terminated and the empty one
        // names fd itself. Any existing destination gives EEXIST.
        let direct = cvt(unsafe { ffi::linkat(fd.0, c"".as_ptr(), self.0, name.as_ptr(), ffi::AT_EMPTY_PATH) });
        if !matches!(direct, Err(Error::Io(ffi::ENOENT))) {
            return direct.map(|_| ());
        }
        // Before Linux 6.10 that needs CAP_DAC_READ_SEARCH and gives ENOENT.
        let source = cstr(&format!("/proc/self/fd/{}", fd.0))?;
        // SAFETY: fd stays open; both paths are terminated. Only the source
        // procfs link is followed. Any existing destination gives EEXIST.
        cvt(unsafe {
            ffi::linkat(ffi::AT_FDCWD, source.as_ptr(), self.0, name.as_ptr(), ffi::AT_SYMLINK_FOLLOW)
        })
        .map(|_| ())
    }
    /// Create a new file exclusively with exactly `mode`, sync it and its parent.
    pub fn write_new_mode(&self, path: &str, bytes: &[u8], mode: u32) -> Result<()> {
        let path = cstr(path)?;
        // SAFETY: parent/path valid, exclusive create prevents replacing any object.
        let fd = Fd(cvt(unsafe {
            ffi::openat(
                self.0,
                path.as_ptr(),
                ffi::O_WRONLY
                    | ffi::O_CREAT
                    | ffi::O_EXCL
                    | ffi::O_NOFOLLOW
                    | ffi::O_CLOEXEC
                    | ffi::O_NONBLOCK,
                0o600u32,
            )
        })?);
        write_all(fd.0, bytes).map_err(|e| Error::Io(e.0))?;
        fd.mode(mode)?;
        fd.sync()?;
        fd.close()?;
        self.sync()
    }
    /// Replace `name` atomically: write a new `.tmp-` file exclusively with
    /// exactly `mode` and sync it, run `step` (a fault checkpoint), then rename
    /// it over `name`. The rename is the commit point: the caller syncs this
    /// directory afterwards and treats a failure from then on as uncertain. A
    /// failure before the rename leaves `name` unchanged (and at most a
    /// `.tmp-` file, which `spam check` removes).
    pub fn replace(&self, name: &str, bytes: &[u8], mode: u32, step: &dyn Fn() -> Result<()>) -> Result<()> {
        let temporary = random_name(".tmp-")?;
        self.write_new_mode(&temporary, bytes, mode)?;
        step()?;
        self.rename(&temporary, self, name)
    }
    pub fn read(&self, path: &str, max: usize, trusted: bool) -> Result<Vec<u8>> {
        let fd = self.open(path, 0)?;
        let st = fd.stat()?;
        if st.st_mode & ffi::S_IFMT != ffi::S_IFREG
            || st.st_nlink != 1
            || st.st_size < 0
            || st.st_size as u64 > max as u64
        {
            return Err(Error::Invalid(
                "expected a bounded single-link regular file",
            ));
        }
        if trusted && (st.st_uid != 0 && st.st_uid != uid() || st.st_mode & 0o022 != 0) {
            return Err(Error::Invalid("unsafe file owner or permissions"));
        }
        let data = fd.read_to_end(max)?;
        fd.close()?;
        Ok(data)
    }
    /// Reads this descriptor to its end, refusing more than `max` bytes.
    pub fn read_to_end(&self, max: usize) -> Result<Vec<u8>> {
        let mut data = Vec::new();
        let mut buffer = [0; 8192];
        loop {
            // SAFETY: buffer is writable for exactly its length.
            let n = unsafe { ffi::read(self.0, buffer.as_mut_ptr().cast(), buffer.len()) };
            if n < 0 {
                if ffi::errno() == ffi::EINTR {
                    continue;
                }
                return Err(Error::Io(ffi::errno()));
            }
            if n == 0 {
                break;
            }
            if n as usize > max - data.len() {
                return Err(Error::Invalid("file exceeds limit"));
            }
            data.extend_from_slice(&buffer[..n as usize]);
        }
        Ok(data)
    }
    pub fn link(&self, path: &str, target: &str) -> Result<()> {
        let path = cstr(path)?;
        let target = cstr(target)?;
        // SAFETY: terminated strings, parent is a valid directory.
        cvt(unsafe { ffi::symlinkat(target.as_ptr(), self.0, path.as_ptr()) }).map(|_| ())
    }
    pub fn readlink(&self, path: &str) -> Result<String> {
        let path = cstr(path)?;
        let mut buffer = [0u8; 4096];
        // SAFETY: writable buffer length and terminated path match their pointers.
        let n = unsafe {
            ffi::readlinkat(
                self.0,
                path.as_ptr(),
                buffer.as_mut_ptr().cast(),
                buffer.len(),
            )
        };
        if n < 0 {
            return Err(Error::Io(ffi::errno()));
        }
        if n as usize == buffer.len() {
            return Err(Error::Invalid("link target too long"));
        }
        core::str::from_utf8(&buffer[..n as usize])
            .map(ToString::to_string)
            .map_err(|_| Error::Invalid("link target is not UTF-8"))
    }
    pub fn rename(&self, old: &str, destination: &Fd, new: &str) -> Result<()> {
        let old = cstr(old)?;
        let new = cstr(new)?;
        // SAFETY: both parents are open directories and both strings are terminated.
        cvt(unsafe { ffi::renameat(self.0, old.as_ptr(), destination.0, new.as_ptr()) }).map(|_| ())
    }
    pub fn unlink(&self, path: &str) -> Result<()> {
        let path = cstr(path)?;
        // SAFETY: path is terminated, only a leaf is removed, never a directory tree.
        cvt(unsafe { ffi::unlinkat(self.0, path.as_ptr(), 0) }).map(|_| ())
    }
    /// Remove the empty directory `path` (one leaf, never followed).
    pub fn remove_dir(&self, path: &str) -> Result<()> {
        let path = cstr(path)?;
        // SAFETY: path is terminated; AT_REMOVEDIR removes only an empty directory.
        cvt(unsafe { ffi::unlinkat(self.0, path.as_ptr(), AT_REMOVEDIR) }).map(|_| ())
    }
    /// Read the entries of this directory in name order. `shown` is the path
    /// the error names when the directory exceeds the 32,768-entry bound.
    pub fn children(&self, shown: &str) -> Result<Vec<String>> {
        let copy = self.dir(".")?;
        // SAFETY: copy owns a readable directory fd. fdopendir takes ownership on success.
        let dir = unsafe { ffi::fdopendir(copy.0) };
        if dir.is_null() {
            return Err(Error::Io(ffi::errno()));
        }
        core::mem::forget(copy);
        let result = (|| {
            let mut names = Vec::new();
            loop {
                // SAFETY: startup initialized this thread's errno slot (D-155);
                // SPAM has no signal handlers or other threads.
                unsafe {
                    ffi::set_errno(0);
                }
                // SAFETY: dir is an owned, open directory stream.
                let p = unsafe { ffi::readdir(dir) };
                if p.is_null() {
                    return if ffi::errno() == 0 {
                        names.sort();
                        Ok(names)
                    } else {
                        Err(Error::Io(ffi::errno()))
                    };
                }
                // SAFETY: readdir validates record bounds; CStr is limited to the
                // d_name field below rather than trusting an unbounded C string.
                let reclen = unsafe { core::ptr::addr_of!((*p).d_reclen).read() } as usize;
                if reclen < 20 {
                    return Err(Error::Invalid("short directory entry"));
                }
                // SAFETY: C readdir checked d_reclen within its buffer. Do not
                // borrow a full 256-byte array from a shorter variable record.
                let raw = unsafe {
                    core::slice::from_raw_parts(
                        core::ptr::addr_of!((*p).d_name).cast::<u8>(),
                        (reclen - 19).min(256),
                    )
                };
                let end = raw
                    .iter()
                    .position(|&b| b == 0)
                    .ok_or(Error::Invalid("unterminated directory entry"))?;
                let text = core::str::from_utf8(&raw[..end])
                    .map_err(|_| Error::Invalid("non-UTF8 state entry"))?;
                if text == "." || text == ".." {
                    continue;
                }
                if text.contains('/') || text.is_empty() {
                    return Err(Error::Invalid("invalid directory entry name"));
                }
                if names.len() >= 32768 {
                    return Err(Error::TooManyEntries(shown.to_string()));
                }
                names.push(text.to_string());
            }
        })();
        // SAFETY: ownership was transferred from copy, and dir is closed exactly once.
        let closed = cvt(unsafe { ffi::closedir(dir) }).map(|_| ());
        result.and_then(|v| closed.map(|_| v))
    }
}
/// Open an absolute directory path component by component. Root-owned sticky
/// ancestors such as /tmp are allowed; every opened child is checked separately.
pub fn absolute(path: &str, create: bool) -> Result<Fd> {
    absolute_with(path, create, Policy::Private, false)
}
/// `absolute` for a scope: missing components are created with the policy's
/// directory mode. With `public` (the system scope's own state path, whose
/// programs are on every PATH) every component must be searchable by everyone.
/// The error for a path component that is a symbolic link or not a directory.
pub const SYMLINK_COMPONENT: &str =
    "a component of the path is a symbolic link or not a directory (spam never follows symbolic links in its state and link paths)";
pub fn absolute_with(path: &str, create: bool, policy: Policy, public: bool) -> Result<Fd> {
    if path.split('/').any(|p| p == "." || p == "..") {
        return Err(Error::Invalid("dot components in state path"));
    }
    if !path.starts_with('/') || path.len() > 4095 {
        return Err(Error::Invalid("state path must be absolute"));
    }
    let root = cstr("/")?;
    // SAFETY: fixed root path, read-only directory flags.
    let mut fd = Fd(cvt(unsafe {
        ffi::openat(
            ffi::AT_FDCWD,
            root.as_ptr(),
            ffi::O_DIRECTORY | ffi::O_CLOEXEC | ffi::O_NOFOLLOW,
        )
    })?);
    for component in path.split('/').filter(|s| !s.is_empty()) {
        if component == "." || component == ".." {
            return Err(Error::Invalid("dot components in state path"));
        }
        fd = match fd.dir(component) {
            Ok(fd) => fd,
            Err(Error::Io(ffi::ENOENT)) if create => match fd.mkdir_managed(component, policy) {
                Ok(next) => next,
                Err(Error::Io(ffi::EEXIST)) => fd.dir(component)?,
                Err(e) => return Err(e),
            },
            // Linux ELOOP (a symbolic link under O_NOFOLLOW) and ENOTDIR.
            Err(Error::Io(40 | 20)) => return Err(Error::Invalid(SYMLINK_COMPONENT)),
            Err(e) => return Err(e),
        };
        let st = fd.stat()?;
        if st.st_uid != 0 && st.st_uid != uid()
            || st.st_mode & 0o022 != 0 && !(st.st_uid == 0 && st.st_mode & 0o1000 != 0)
        {
            return Err(Error::Invalid("unsafe state path ancestor"));
        }
        if public && st.st_mode & 0o001 == 0 {
            return Err(Error::Invalid(
                "system state path must be searchable by every user",
            ));
        }
    }
    Ok(fd)
}
/// The directory holding a key file named on the command line, opened along the
/// state-path rule, and the file's name in it.
fn trusted_location(path: &str) -> Result<(Fd, String)> {
    if path.is_empty() || path.ends_with('/') {
        return Err(Error::Invalid("expected a trusted key file"));
    }
    let absolute_path = if path.starts_with('/') {
        path.to_string()
    } else {
        let mut buffer = [0u8; 4096];
        // SAFETY: buffer is writable for exactly its length; getcwd returns
        // a terminated string on success or NULL on error.
        if unsafe { ffi::getcwd(buffer.as_mut_ptr().cast(), buffer.len()) }.is_null() {
            return Err(Error::Io(ffi::errno()));
        }
        let cwd = CStr::from_bytes_until_nul(&buffer)
            .map_err(|_| Error::Invalid("unterminated working directory"))?
            .to_str()
            .map_err(|_| Error::Invalid("working directory is not UTF-8"))?;
        format!("{}/{}", cwd, path)
    };
    let mut components: Vec<&str> = absolute_path
        .split('/')
        .filter(|p| !p.is_empty() && *p != ".")
        .collect();
    if components.contains(&"..") {
        return Err(Error::Invalid("parent components in trusted key path"));
    }
    let leaf = components
        .pop()
        .ok_or(Error::Invalid("expected key file"))?;
    let directory = absolute(&format!("/{}", components.join("/")), false)?;
    Ok((directory, leaf.to_string()))
}
/// Read a signing key file: its directories follow the state-path rule (as for
/// trusted public keys) and the file must be this user's own single-link regular
/// file that neither group nor others may read or write (D-133).
pub fn read_secret(path: &str, max: usize) -> Result<Vec<u8>> {
    let (directory, leaf) = trusted_location(path)?;
    let fd = directory.open(&leaf, 0)?;
    let st = fd.stat()?;
    if st.st_mode & ffi::S_IFMT != ffi::S_IFREG || st.st_nlink != 1 {
        return Err(Error::Invalid("the signing key must be a single-link regular file"));
    }
    if st.st_uid != uid() || !matches!(st.st_mode & 0o7777, 0o600 | 0o400) {
        return Err(Error::Invalid(
            "the signing key file must belong to you and be readable by nobody else, mode 0600 or 0400 (chmod 600)",
        ));
    }
    fd.no_access_acl()?;
    if st.st_size < 0 || st.st_size as u64 > max as u64 {
        return Err(Error::Invalid("the signing key file is too large"));
    }
    // One buffer, never grown, so no copy of the key is left in freed memory; the
    // caller wipes all of it (`wipe`).
    let mut data = alloc::vec![0u8; max + 1];
    let mut len = 0;
    while len < data.len() {
        // SAFETY: the pointer and length lie inside `data`.
        let n = unsafe { ffi::read(fd.0, data[len..].as_mut_ptr().cast(), data.len() - len) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            let e = ffi::errno();
            wipe(&mut data);
            return Err(Error::Io(e));
        }
        if n == 0 {
            break;
        }
        len += n as usize;
    }
    if len > max {
        wipe(&mut data);
        return Err(Error::Invalid("the signing key file is too large"));
    }
    data.truncate(len);
    Ok(data)
}
/// Overwrite all of a secret buffer, its unused capacity included, then empty it.
pub fn wipe(data: &mut Vec<u8>) {
    data.resize(data.capacity(), 0);
    for b in data.iter_mut() {
        // SAFETY: b is a valid, aligned byte of the buffer; volatile so the
        // compiler keeps the store although the buffer is dropped afterwards.
        unsafe { core::ptr::write_volatile(b, 0) };
    }
    data.clear();
}
pub fn read_external(path: &str, max: usize, trusted: bool) -> Result<Vec<u8>> {
    if trusted {
        let (directory, leaf) = trusted_location(path)?;
        return directory.read(&leaf, max, true);
    }
    let dot = cstr(".")?;
    // SAFETY: fixed current-directory path. Archives are untrusted bytes; final
    // symlinks/non-regular objects are refused before reading them.
    let fd = Fd(cvt(unsafe {
        ffi::openat(
            ffi::AT_FDCWD,
            dot.as_ptr(),
            ffi::O_DIRECTORY | ffi::O_CLOEXEC,
        )
    })?);
    fd.read(path, max, false)
}
/// The wall clock in whole seconds since the Unix epoch (repository metadata
/// expiry and clock checks, D-091). A clock before 1970 is an error.
pub fn now() -> Result<u64> {
    let mut ts = ffi::Timespec { tv_sec: 0, tv_nsec: 0 };
    // SAFETY: ts is a writable C timespec; CLOCK_REALTIME is a valid clock id.
    cvt(unsafe { ffi::clock_gettime(ffi::CLOCK_REALTIME, &mut ts) })?;
    u64::try_from(ts.tv_sec).map_err(|_| Error::Invalid("the system clock is before 1970"))
}
pub fn random_name(prefix: &str) -> Result<String> {
    let mut bytes = [0u8; 16];
    // SAFETY: output array is writable for exactly bytes.len() bytes.
    cvt(unsafe { slopcrypto::slop_getrandom(bytes.as_mut_ptr().cast(), bytes.len()) })?;
    let mut text = prefix.to_string();
    for b in bytes {
        text.push_str(&format!("{:02x}", b));
    }
    Ok(text)
}
pub fn environment(name: &str) -> Option<String> {
    let name = CString::new(name).ok()?;
    // SAFETY: name is terminated. getenv returns a string readable until this
    // thread's next getenv or exit (D-160; caller-installed environ arrays stay
    // caller-managed), and it is copied below before either event.
    let value = unsafe { ffi::getenv(name.as_ptr()) };
    if value.is_null() {
        return None;
    }
    // SAFETY: getenv's return points to a terminated environment string.
    unsafe { CStr::from_ptr(value) }
        .to_str()
        .ok()
        .map(ToString::to_string)
}
