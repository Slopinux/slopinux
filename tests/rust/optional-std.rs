#![feature(restricted_std)]
#![feature(io_error_input_output_error, io_error_too_many_open_files)]

use std::collections::HashMap;
use std::ffi::OsString;
use std::fs::{self, OpenOptions};
use std::io::{self, Read, Seek, SeekFrom, Write};
use std::net::{Shutdown, TcpListener, TcpStream, ToSocketAddrs, UdpSocket};
use std::process::{Command, Stdio};
use std::sync::atomic::{AtomicBool, AtomicUsize, Ordering};
use std::sync::{Barrier, Mutex};
use std::thread;
use std::time::{Duration, Instant};

unsafe extern "C" {
    fn slop_test_dirent_fail(mode: i32);
    fn slop_test_dirent_closed() -> i32;
    fn slop_test_blackhole_start(port: *mut i32) -> i32;
    fn slop_test_blackhole_stop();
    fn slop_test_signal_storm_start() -> i32;
    fn slop_test_signal_storm_stop() -> i32;
    fn slop_test_std_fds_open() -> i32;
    fn slop_test_fail_read();
    fn slop_test_no_children() -> i32;
    fn slop_test_spawns() -> i32;
    fn close(fd: i32) -> i32;
}

static DROPS: AtomicUsize = AtomicUsize::new(0);

struct AtExit;

impl Drop for AtExit {
    fn drop(&mut self) {
        DROPS.fetch_add(1, Ordering::SeqCst);
        if thread::current().name() == Some("main") {
            writeln!(io::stderr(), "std: tls dropped").unwrap();
        }
    }
}

thread_local! { static EXIT: AtExit = const { AtExit }; }

fn test_env_and_args() {
    // SAFETY: the test is single-threaded while it mutates the environment.
    unsafe {
        std::env::set_var("STD_RUST_ENV", "first");
    }
    assert_eq!(std::env::var("STD_RUST_ENV").unwrap(), "first");
    assert!(std::env::vars_os().any(|(k, v)| k == "STD_RUST_ENV" && v == "first"));
    // SAFETY: no other thread is reading the environment here.
    unsafe {
        std::env::remove_var("STD_RUST_ENV");
    }
    assert!(std::env::var_os("STD_RUST_ENV").is_none());
    let args: Vec<OsString> = std::env::args_os().collect();
    assert!(!args.is_empty());
    let cwd = std::env::current_dir().unwrap();
    assert!(cwd.is_absolute());
    assert!(std::env::temp_dir().is_absolute());
    let fds = std::io::pipe().expect("std::io::pipe");
    let (mut reader, mut writer) = fds;
    writer.write_all(b"pipe").unwrap();
    drop(writer);
    let mut text = Vec::new();
    reader.read_to_end(&mut text).unwrap();
    assert_eq!(text, b"pipe");
}

fn test_fs() {
    fn portable<T: Send + Sync>() {}
    portable::<fs::ReadDir>();
    let base = "/std-r5-fs";
    fs::create_dir_all(format!("{base}/sub")).unwrap();
    let path = format!("{base}/sub/file.txt");
    let mut file = OpenOptions::new()
        .read(true)
        .write(true)
        .create_new(true)
        .open(&path)
        .unwrap();
    file.write_all(b"hello world").unwrap();
    file.sync_all().unwrap();
    file.seek(SeekFrom::Start(6)).unwrap();
    let mut clipped = [0u8; 5];
    file.read_exact(&mut clipped).unwrap();
    assert_eq!(&clipped, b"world");
    assert_eq!(file.stream_position().unwrap(), 11);
    let cloned = file.try_clone().unwrap();
    let mut from_clone = [0u8; 5];
    let mut cloned_mut = cloned;
    cloned_mut.seek(SeekFrom::Start(0)).unwrap();
    cloned_mut.read_exact(&mut from_clone).unwrap();
    assert_eq!(&from_clone, b"hello");
    let attr = file.metadata().unwrap();
    assert!(attr.is_file());
    assert_eq!(attr.len(), 11);
    assert!(attr.modified().is_ok());
    assert!(attr.accessed().is_ok());
    let mut perms = attr.permissions();
    assert!(!perms.readonly());
    perms.set_readonly(true);
    file.set_permissions(perms).unwrap();
    assert!(fs::metadata(&path).unwrap().permissions().readonly());
    drop(file);
    assert_eq!(fs::read_to_string(&path).unwrap(), "hello world");
    fs::set_permissions(&path, fs::metadata(&path).unwrap().permissions()).unwrap();
    assert!(OpenOptions::new().write(true).create_new(true).open(&path).is_err());
    let copy_path = format!("{base}/sub/copy.txt");
    assert_eq!(fs::copy(&path, &copy_path).unwrap(), 11);
    let renamed = format!("{base}/sub/moved.txt");
    fs::rename(&copy_path, &renamed).unwrap();
    #[allow(deprecated)]
    fs::soft_link("moved.txt", format!("{base}/sub/link")).unwrap();
    assert_eq!(fs::read_link(format!("{base}/sub/link")).unwrap().to_string_lossy(), "moved.txt");
    assert!(fs::symlink_metadata(format!("{base}/sub/link")).unwrap().file_type().is_symlink());
    let canon = fs::canonicalize(format!("{base}/sub/link")).unwrap();
    assert!(canon.is_absolute());
    assert!(canon.ends_with("moved.txt"));
    let mut entries: Vec<_> = fs::read_dir(format!("{base}/sub"))
        .unwrap()
        .map(|entry| entry.unwrap().file_name())
        .collect();
    entries.sort();
    assert_eq!(entries, ["file.txt", "link", "moved.txt"]);
    // A readdir error closes the directory once; later next() calls are None.
    let closed_before = unsafe { slop_test_dirent_closed() };
    unsafe { slop_test_dirent_fail(1) };
    let mut failing = fs::read_dir(format!("{base}/sub")).unwrap();
    let error = failing.next().expect("first next returns the error").unwrap_err();
    assert_eq!(error.raw_os_error(), Some(5));
    assert_eq!(unsafe { slop_test_dirent_closed() }, closed_before + 1);
    assert!(failing.next().is_none(), "a failed ReadDir stays finished");
    drop(failing);
    assert_eq!(unsafe { slop_test_dirent_closed() }, closed_before + 1);
    unsafe { slop_test_dirent_fail(0) };
    assert_eq!(OpenOptions::new().append(true).truncate(true).open(&path)
        .unwrap_err().kind(), io::ErrorKind::InvalidInput);
    assert_eq!(fs::read(&path).unwrap(), b"hello world");
    fs::write(format!("{base}/keep"), b"sibling").unwrap();
    fs::remove_dir_all(format!("{base}/sub")).unwrap();
    assert_eq!(fs::read(format!("{base}/keep")).unwrap(), b"sibling");
    fs::remove_file(format!("{base}/keep")).unwrap();
    fs::remove_dir(base).unwrap();
    assert!(!std::path::Path::new(base).exists());
}

fn test_port_regressions() {
    let mut failures = Vec::new();
    for (code, expected) in [(5, io::ErrorKind::InputOutputError),
                             (7, io::ErrorKind::ArgumentListTooLong),
                             (23, io::ErrorKind::TooManyOpenFiles),
                             (24, io::ErrorKind::TooManyOpenFiles)] {
        if io::Error::from_raw_os_error(code).kind() != expected {
            failures.push(format!("errno {code}"));
        }
    }
    let path = "/vectors";
    let mut file = fs::File::create(path).unwrap();
    let parts = vec![io::IoSlice::new(b"x"); 1025];
    if file.write_vectored(&parts).ok() != Some(1024) || fs::read(path).unwrap() != vec![b'x'; 1024] {
        failures.push("write_vectored".into());
    }
    drop(file);
    fs::write(path, [b'y'; 1025]).unwrap();
    let mut data = [0; 1025];
    let mut parts: Vec<_> = data.chunks_mut(1).map(io::IoSliceMut::new).collect();
    if fs::File::open(path).unwrap().read_vectored(&mut parts).ok() != Some(1024)
        || data[..1024] != [b'y'; 1024] || data[1024] != 0 {
        failures.push("read_vectored".into());
    }
    fs::remove_file(path).unwrap();

    let before = unsafe { slop_test_spawns() };
    let both = Command::new("/init").arg("bulk").output().unwrap();
    assert!(both.status.success());
    assert_eq!(both.stdout, vec![b'o'; 262144]);
    assert_eq!(both.stderr, vec![b'e'; 262144]);
    if unsafe { slop_test_spawns() } != before {
        failures.push("output reader thread".into());
    }
    for mode in ["stdout", "stderr", "both"] {
        let mut cmd = Command::new("/init");
        cmd.arg("streams");
        if mode == "stdout" { cmd.stderr(Stdio::null()); }
        if mode == "stderr" { cmd.stdout(Stdio::null()); }
        unsafe { slop_test_fail_read() };
        assert_eq!(cmd.output().unwrap_err().raw_os_error(), Some(5));
        if unsafe { slop_test_no_children() } != 1 {
            failures.push(format!("unreaped {mode}"));
        }
    }
    if !Command::new("/init").arg("close-after-start").status().unwrap().success()
        || !fs::read("/redirect").unwrap().is_empty() {
        failures.push("exec error pipe".into());
    }
    fs::remove_file("/redirect").unwrap();
    if !failures.is_empty() {
        eprintln!("Rust port failures: {failures:?}");
        std::process::exit(1);
    }
}

fn test_process() {
    test_port_regressions();
    for len in [4095, 4200, 5000] {
        assert_eq!(Command::new("x".repeat(len)).spawn().unwrap_err().raw_os_error(), Some(36));
    }
    let mut child = Command::new("/init").arg("helper").stdout(Stdio::null()).spawn().unwrap();
    assert_eq!(child.wait().unwrap().code(), Some(37));
    child.kill().unwrap();
    let swapped = Command::new("/init").arg("swap").output().unwrap();
    assert!(swapped.status.success());
    assert_eq!(swapped.stdout, b"err");
    assert_eq!(swapped.stderr, b"out");
    // Signals interrupt output() reads; EINTR is retried without losing data.
    unsafe { assert_eq!(slop_test_signal_storm_start(), 0) };
    let slow = Command::new("/init").arg("slow").output().unwrap();
    unsafe { assert_eq!(slop_test_signal_storm_stop(), 0) };
    assert_eq!(slow.status.code(), Some(0));
    assert_eq!(slow.stdout, b"slow\n");
    assert!(slow.stderr.is_empty());
    let output = Command::new("/init")
        .arg("helper")
        .env("STD_CHILD", "ok")
        .stdin(Stdio::null())
        .output()
        .unwrap();
    assert_eq!(output.status.code(), Some(37));
    assert!(!output.status.success());
    assert_eq!(output.stdout, b"helper:ok\n");
    assert!(output.stderr.is_empty());
    let status = Command::new("/init")
        .arg("helper")
        .env_remove("STD_CHILD")
        .stdout(Stdio::null())
        .stderr(Stdio::null())
        .status()
        .unwrap();
    assert_eq!(status.code(), Some(37));
    let err = Command::new("/no-such-std-program").status().unwrap_err();
    assert_eq!(err.kind(), io::ErrorKind::NotFound);
}

fn test_network() {
    for (code, kind) in [(111, io::ErrorKind::ConnectionRefused), (104, io::ErrorKind::ConnectionReset),
                         (98, io::ErrorKind::AddrInUse), (113, io::ErrorKind::HostUnreachable),
                         (39, io::ErrorKind::DirectoryNotEmpty), (30, io::ErrorKind::ReadOnlyFilesystem)] {
        assert_eq!(io::Error::from_raw_os_error(code).kind(), kind);
    }
    let listener = TcpListener::bind("127.0.0.1:0").unwrap();
    let addr = listener.local_addr().unwrap();
    assert_eq!(TcpStream::connect_timeout(&addr, Duration::ZERO).unwrap_err().kind(),
               io::ErrorKind::InvalidInput);
    // A full accept queue means a second connect waits for the timeout. Signals
    // during connect_timeout must not restart its deadline.
    let mut blackhole_port = 0i32;
    unsafe { assert_eq!(slop_test_blackhole_start(&mut blackhole_port), 0) };
    let blackhole = std::net::SocketAddr::from(([127u8, 0, 0, 1], blackhole_port as u16));
    let stopped = AtomicBool::new(false);
    unsafe { assert_eq!(slop_test_signal_storm_start(), 0) };
    thread::scope(|scope| {
        scope.spawn(|| {
            thread::sleep(Duration::from_millis(500));
            if !stopped.swap(true, Ordering::SeqCst) {
                unsafe { assert_eq!(slop_test_signal_storm_stop(), 0) };
            }
        });
        let start = Instant::now();
        let err = TcpStream::connect_timeout(&blackhole, Duration::from_millis(50)).unwrap_err();
        let elapsed = start.elapsed();
        if !stopped.swap(true, Ordering::SeqCst) {
            unsafe { assert_eq!(slop_test_signal_storm_stop(), 0) };
        }
        assert_eq!(err.kind(), io::ErrorKind::TimedOut);
        assert!(elapsed < Duration::from_millis(300),
                "connect_timeout deadline restarted: {:?}", elapsed);
    });
    unsafe { slop_test_blackhole_stop() };
    let server = thread::spawn(move || {
        let (mut stream, peer) = listener.accept().unwrap();
        let mut buf = [0u8; 5];
        stream.read_exact(&mut buf).unwrap();
        assert_eq!(&buf, b"hello");
        stream.write_all(b"world").unwrap();
        stream.shutdown(Shutdown::Write).unwrap();
        peer
    });
    let mut stream = TcpStream::connect(addr).unwrap();
    assert_eq!(stream.set_read_timeout(Some(Duration::ZERO)).unwrap_err().kind(),
               io::ErrorKind::InvalidInput);
    stream.set_write_timeout(Some(Duration::from_nanos(1))).unwrap();
    assert!(stream.write_timeout().unwrap().is_some());
    assert_eq!(stream.peer_addr().unwrap(), addr);
    let local = stream.local_addr().unwrap();
    stream.set_nodelay(true).unwrap();
    assert!(stream.nodelay().unwrap());
    stream.set_read_timeout(Some(Duration::from_secs(2))).unwrap();
    assert_eq!(stream.read_timeout().unwrap(), Some(Duration::from_secs(2)));
    stream.set_write_timeout(Some(Duration::from_millis(500))).unwrap();
    assert_eq!(stream.write_timeout().unwrap(), Some(Duration::from_millis(500)));
    stream.write_all(b"hello").unwrap();
    stream.shutdown(Shutdown::Write).unwrap();
    let mut response = Vec::new();
    stream.read_to_end(&mut response).unwrap();
    assert_eq!(response, b"world");
    assert_eq!(server.join().unwrap(), local);
    let looked: Vec<_> = ("127.0.0.1", addr.port())
        .to_socket_addrs()
        .unwrap()
        .collect();
    assert!(looked.contains(&addr));
    let udp_a = UdpSocket::bind("127.0.0.1:0").unwrap();
    let udp_b = UdpSocket::bind("127.0.0.1:0").unwrap();
    let b_addr = udp_b.local_addr().unwrap();
    udp_a.send_to(b"udp", b_addr).unwrap();
    let mut datagram = [0u8; 8];
    let (n, from) = udp_b.recv_from(&mut datagram).unwrap();
    assert_eq!(&datagram[..n], b"udp");
    assert_eq!(from, udp_a.local_addr().unwrap());
}

fn main() {
    if std::env::args().nth(1).as_deref() == Some("bulk") {
        for _ in 0..32 {
            io::stderr().write_all(&[b'e'; 8192]).unwrap();
            io::stdout().write_all(&[b'o'; 8192]).unwrap();
        }
        return;
    }
    if std::env::args().nth(1).as_deref() == Some("close-after-start") {
        let file = fs::File::create("/redirect").unwrap();
        // This helper owns its standard streams. Force pipe2 to return [0, 1].
        for fd in 0..3 {
            assert_eq!(unsafe { close(fd) }, 0);
        }
        assert_eq!(Command::new("/missing").stdout(file).spawn().unwrap_err().raw_os_error(), Some(2));
        return;
    }
    if std::env::args().nth(1).as_deref() == Some("closed-fds") {
        assert_eq!(unsafe { slop_test_std_fds_open() }, 3,
                   "descriptors 0 to 2 must be reserved at startup");
        let mut input = String::new();
        assert_eq!(io::stdin().read_line(&mut input).unwrap(), 0);
        io::stdout().write_all(b"ignored").unwrap();
        io::stdout().flush().unwrap();
        io::stderr().write_all(b"ignored").unwrap();
        return;
    }
    if std::env::args().nth(1).as_deref() == Some("swap") {
        assert!(Command::new("/init").arg("streams").stdout(io::stderr())
            .stderr(io::stdout()).status().unwrap().success());
        return;
    }
    EXIT.with(|_| {});
    let mut values = HashMap::new();
    for i in 0..128 {
        values.insert(i, format!("value-{i}"));
    }
    assert_eq!(values[&127], "value-127");
    test_env_and_args();
    println!("Hello from Slopinux!");
    let ready = Barrier::new(4);
    let counter = Mutex::new(0);
    thread::scope(|scope| {
        let workers: Vec<_> = (0..4)
            .map(|_| {
                scope.spawn(|| {
                    EXIT.with(|_| {});
                    ready.wait();
                    for _ in 0..1000 {
                        *counter.lock().unwrap() += 1;
                    }
                    values[&42].clone()
                })
            })
            .collect();
        for worker in workers {
            assert_eq!(worker.join().unwrap(), "value-42");
        }
    });
    assert_eq!(*counter.lock().unwrap(), 4000);
    assert_eq!(DROPS.load(Ordering::SeqCst), 4);
    println!("std: threads joined");
    test_fs();
    println!("std: fs ok");
    test_process();
    println!("std: process ok");
    test_network();
    println!("std: network ok");
}
