//! End-to-end slopinit test, run as the "selftest" service in QEMU. It talks to the
//! real slopctl/sloplog binaries, checks the mounts, environment, service lifecycle,
//! journal and orphan reaping, then shuts the VM down the way the image's mode file
//! asks (slopctl poweroff or reboot, SIGTERM or SIGINT to PID 1).

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;

use sloplibc::cstr::{until_nul, CStringArray};
use sloplibc::errno::Errno;
use sloplibc::fd::{self, Fd, O_CLOEXEC, O_CREAT, O_RDONLY, O_TRUNC, O_WRONLY};
use sloplibc::fs;
use sloplibc::global::Global;
use sloplibc::poll::{self, PollFd, POLLHUP, POLLIN};
use sloplibc::process::{self, Pid};
use sloplibc::signal::{self, SIGINT, SIGTERM};
use sloplibc::time::{self, Timespec, CLOCK_MONOTONIC};
use sloplibc::{env, println};

sloplibc::entry!(main);

static FAILURES: Global<u32> = Global::new(0);

fn sleep_ms(ms: u32) {
    let mut request = Timespec { tv_sec: i64::from(ms / 1000), tv_nsec: i64::from(ms % 1000) * 1_000_000 };
    while let Err((Errno::EINTR, left)) = time::nanosleep(&request) {
        request = left;
    }
}

fn now_ms() -> u64 {
    match time::clock_gettime(CLOCK_MONOTONIC) {
        Ok(ts) => (ts.tv_sec as u64) * 1000 + (ts.tv_nsec as u64) / 1_000_000,
        Err(_) => 0,
    }
}

fn check(condition: bool, what: &str) {
    if condition {
        println!("slopinit-selftest: PASS: {what}");
    } else {
        FAILURES.with(|failures| *failures += 1);
        println!("slopinit-selftest: FAIL: {what}");
    }
}

fn contains(haystack: &[u8], needle: &str) -> bool {
    let needle = needle.as_bytes();
    needle.is_empty() || haystack.windows(needle.len()).any(|window| window == needle)
}

/// Non-overlapping occurrences of `needle` in `haystack`.
fn count_occurrences(haystack: &[u8], needle: &str) -> usize {
    let needle = needle.as_bytes();
    let mut count = 0;
    let mut rest = haystack;
    while let Some(at) = rest.windows(needle.len()).position(|window| window == needle) {
        count += 1;
        rest = &rest[at + needle.len()..];
    }
    count
}

/// Starts `argv[0]` with `argv`, its standard output and error going into a pipe.
/// Returns the read end and the child, or `None` if the pipe or fork failed.
fn start_capture(argv: &[&[u8]]) -> Option<(Fd, Pid)> {
    let args = CStringArray::from_slices(argv).ok()?;
    let [read_end, write_end] = fd::pipe2(O_CLOEXEC).ok()?;
    let forked = process::fork();
    if let Ok(0) = forked {
        let _ = fd::dup2(write_end, 1);
        let _ = fd::dup2(write_end, 2);
        let _ = fd::close(read_end);
        if write_end > 2 {
            let _ = fd::close(write_end);
        }
        let _ = process::execv(argv[0], &args);
        process::_exit(127);
    }
    let _ = fd::close(write_end);
    match forked {
        Ok(pid) => Some((read_end, pid)),
        Err(_) => {
            let _ = fd::close(read_end);
            None
        }
    }
}

/// Runs `argv[0]` with `argv` and collects its standard output and error, of which at
/// most `cap - 1` bytes are kept (as a C string: up to the first NUL). Returns the
/// exit status, 128 + the signal number for a process killed by a signal, or -1 if it
/// could not be run.
fn run_capture(argv: &[&[u8]], cap: usize, output: &mut Vec<u8>) -> i32 {
    output.clear();
    let Some((read_end, pid)) = start_capture(argv) else { return -1 };
    let mut buffer = [0u8; 4096];
    loop {
        match fd::read(read_end, &mut buffer) {
            Ok(0) => break,
            Ok(got) => {
                let room = cap.saturating_sub(1).saturating_sub(output.len());
                output.extend_from_slice(&buffer[..got.min(room)]);
            }
            Err(Errno::EINTR) => {}
            Err(_) => break,
        }
    }
    let _ = fd::close(read_end);
    let end = until_nul(output).len();
    output.truncate(end);
    let status = loop {
        match process::waitpid(pid, 0) {
            Ok((_, status)) => break status,
            Err(Errno::EINTR) => {}
            Err(_) => return -1,
        }
    };
    if status.exited() {
        status.exit_status()
    } else if status.signaled() {
        128 + status.term_signal()
    } else {
        -1
    }
}

/// Reads from `fd` until `needle` appears or `timeout_ms` passes. The bound is time,
/// not the number of reads, so a talkative writer cannot use it up early. When the
/// buffer of `cap` bytes fills, the newer half is kept (a sliding tail), so a late
/// needle is still found.
fn read_until(fd: Fd, cap: usize, needle: &str, timeout_ms: u64) -> bool {
    let mut output = alloc::vec![0u8; cap];
    let mut used = 0usize;
    let deadline = now_ms() + timeout_ms;

    if cap < 2 {
        return false;
    }
    loop {
        let now = now_ms();
        if now >= deadline {
            return false;
        }
        let mut descriptor = [PollFd::new(fd, POLLIN | POLLHUP)];
        match poll::poll(&mut descriptor, (deadline - now).min(250) as i32) {
            Ok(0) => continue,
            Ok(_) => {}
            Err(Errno::EINTR) => continue,
            Err(_) => return false,
        }
        if used + 1 >= cap {
            let keep = (cap - 1) / 2;
            output.copy_within(used - keep..used, 0);
            used = keep;
        }
        match fd::read(fd, &mut output[used..cap - 1]) {
            Ok(0) => return contains(until_nul(&output[..used]), needle),
            Ok(got) => {
                used += got;
                if contains(until_nul(&output[..used]), needle) {
                    return true;
                }
            }
            Err(Errno::EINTR) => {}
            Err(_) => return false,
        }
    }
}

/// Runs `program` with up to two arguments; see [`run_capture`].
fn run(program: &str, arg1: Option<&str>, arg2: Option<&str>, cap: usize, output: &mut Vec<u8>) -> i32 {
    let mut argv: Vec<&[u8]> = Vec::new();
    argv.push(program.as_bytes());
    if let Some(arg1) = arg1 {
        argv.push(arg1.as_bytes());
        if let Some(arg2) = arg2 {
            argv.push(arg2.as_bytes());
        }
    }
    run_capture(&argv, cap, output)
}

/// `value` in decimal. (`alloc::format!` is not used: the toolchain's prebuilt `alloc`
/// links its formatting code with an unwinding path Slopinux does not provide.)
fn decimal(value: i32) -> Vec<u8> {
    let mut digits = Vec::new();
    let mut rest = value.unsigned_abs();
    loop {
        digits.push(b'0' + (rest % 10) as u8);
        rest /= 10;
        if rest == 0 {
            break;
        }
    }
    if value < 0 {
        digits.push(b'-');
    }
    digits.reverse();
    digits
}

fn env_is(name: &[u8], value: &[u8]) -> bool {
    env::get(name).as_deref() == Some(value)
}

fn test_mounts_and_environment() {
    const CAP: usize = 4096;
    let mut output = Vec::new();

    check(
        fs::stat(b"/").is_ok_and(|st| st.is_dir() && st.st_mode & 0o777 == 0o755),
        "/ is a 0755 directory",
    );
    check(fs::stat(b"/proc/self/stat").is_ok_and(|st| st.is_file()), "/proc is mounted");
    check(fs::stat(b"/sys/kernel").is_ok_and(|st| st.is_dir()), "/sys is mounted");
    check(
        fs::stat(b"/dev/console").is_ok_and(|st| st.is_char_device()),
        "/dev/console is a character device",
    );
    check(fs::stat(b"/dev/null").is_ok_and(|st| st.is_char_device()), "devtmpfs provides /dev/null");
    check(fs::stat(b"/run").is_ok_and(|st| st.is_dir()), "/run exists");
    {
        let probe = fd::open(b"/run/slop/selftest-probe", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0o600);
        check(probe.is_ok(), "/run is writable");
        if let Ok(probe) = probe {
            let _ = fd::write(probe, b"ok");
            let _ = fd::close(probe);
            let _ = fs::unlink(b"/run/slop/selftest-probe");
        }
    }
    check(env_is(b"PATH", b"/bin"), "PATH is set");
    check(env_is(b"HOME", b"/root"), "HOME is set");
    check(env_is(b"USER", b"root"), "USER is set");
    check(env_is(b"TERM", b"linux"), "TERM is set");
    check(env_is(b"SHELL", b"/bin/slopsh"), "SHELL points to Slopsh");

    check(run("/bin/slopctl", Some("list"), None, CAP, &mut output) == 0, "slopctl list succeeds");
    check(
        contains(&output, "logger")
            && contains(&output, "sleeper")
            && contains(&output, "flaky")
            && contains(&output, "stubborn"),
        "slopctl list shows the boot services and does not truncate at END",
    );
    check(
        run("/bin/slopctl", Some("status"), Some("sleeper"), CAP, &mut output) == 0
            && contains(&output, "state=running"),
        "sleeper is running",
    );
}

fn test_slopbox() {
    const CAP: usize = 4096;
    let mut output = Vec::new();

    check(
        run("/bin/slopbox", Some("echo"), Some("hello"), CAP, &mut output) == 0 && contains(&output, "hello\n"),
        "slopbox echo runs",
    );
    check(
        run("/bin/echo", Some("from-symlink"), None, CAP, &mut output) == 0
            && contains(&output, "from-symlink\n"),
        "slopbox dispatches through a command symlink",
    );
    check(
        run("/bin/slopbox", Some("pwd"), None, CAP, &mut output) == 0 && contains(&output, "/\n"),
        "slopbox pwd runs",
    );
    check(
        run("/bin/slopbox", Some("ls"), Some("/"), CAP, &mut output) == 0
            && contains(&output, "bin")
            && contains(&output, "etc"),
        "slopbox ls runs",
    );
    check(
        run("/bin/slopbox", Some("cat"), Some("/etc/slop/services/available/hello.conf"), CAP, &mut output) == 0
            && contains(&output, "exec = /bin/slopinit-test-service"),
        "slopbox cat reads a unit",
    );
    check(
        run("/bin/slopbox", Some("uname"), Some("-s"), CAP, &mut output) == 0 && contains(&output, "Linux"),
        "slopbox uname runs",
    );
    check(run("/bin/slopbox", Some("printf"), Some("x=%d"), CAP, &mut output) == 0, "slopbox printf runs");
}

fn test_slopbox_tools() {
    const CAP: usize = 8192;
    let mut output = Vec::new();
    let pid = decimal(process::getpid());
    let find_args: [&[u8]; 5] =
        [b"/bin/slopbox", b"find", b"/etc/slop/services/available", b"-name", b"*.conf"];
    let grep_args: [&[u8]; 4] =
        [b"/bin/slopbox", b"grep", b"exec", b"/etc/slop/services/available/hello.conf"];
    let sort_args: [&[u8]; 4] = [b"/bin/slopbox", b"sort", b"-n", b"/tmp/slopbox-sort"];
    let ps_args: [&[u8]; 2] = [b"/bin/slopbox", b"ps"];
    let kill_args: [&[u8]; 4] = [b"/bin/slopbox", b"kill", b"-0", &pid];
    let kill_bad_args: [&[u8]; 4] = [b"/bin/slopbox", b"kill", b"-BOGUS", &pid];
    let df_args: [&[u8]; 3] = [b"/bin/slopbox", b"df", b"/"];
    let df_mount_args: [&[u8]; 3] = [b"/bin/slopbox", b"df", b"/tmp/slopbox-mnt"];
    let mount_args: [&[u8]; 8] = [
        b"/bin/slopbox",
        b"mount",
        b"-t",
        b"tmpfs",
        b"-o",
        b"exec,relatime,mode=755",
        b"tmpfs",
        b"/tmp/slopbox-mnt",
    ];
    let mount_strict_args: [&[u8]; 8] = [
        b"/bin/slopbox",
        b"mount",
        b"-t",
        b"tmpfs",
        b"-o",
        b"strictatime,mode=755",
        b"tmpfs",
        b"/tmp/slopbox-mnt",
    ];
    let umount_args: [&[u8]; 3] = [b"/bin/slopbox", b"umount", b"/tmp/slopbox-mnt"];
    let dmesg_args: [&[u8]; 2] = [b"/bin/slopbox", b"dmesg"];

    check(
        run_capture(&find_args, CAP, &mut output) == 0 && contains(&output, "hello.conf"),
        "slopbox find finds a unit file",
    );
    check(
        run_capture(&grep_args, CAP, &mut output) == 0 && contains(&output, "exec = /bin/slopinit-test-service"),
        "slopbox grep finds the unit exec line",
    );

    let input = fd::open(b"/tmp/slopbox-sort", O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0o600);
    check(input.is_ok(), "slopbox sort creates its input");
    if let Ok(input) = input {
        check(fd::write(input, b"10\n2\n1\n") == Ok(7), "slopbox sort writes its input");
        check(fd::close(input).is_ok(), "slopbox sort closes its input");
        check(
            run_capture(&sort_args, CAP, &mut output) == 0 && output == b"1\n2\n10\n",
            "slopbox sort -n sorts numerically",
        );
        check(fs::unlink(b"/tmp/slopbox-sort").is_ok(), "slopbox sort removes its input");
    }

    check(
        run_capture(&ps_args, CAP, &mut output) == 0 && contains(&output, "PID") && contains(&output, "PPID"),
        "slopbox ps lists processes",
    );
    check(run_capture(&kill_args, CAP, &mut output) == 0, "slopbox kill -0 checks its own process");
    check(run_capture(&kill_bad_args, CAP, &mut output) == 2, "slopbox kill rejects an unknown signal");

    check(
        run_capture(&df_args, CAP, &mut output) == 0
            && contains(&output, "Filesystem")
            && contains(&output, "Use%"),
        "slopbox df reports the root filesystem",
    );

    let _ = fs::rmdir(b"/tmp/slopbox-mnt");
    check(fs::mkdir(b"/tmp/slopbox-mnt", 0o700).is_ok(), "slopbox mount creates its mount point");
    let mounted = run_capture(&mount_args, CAP, &mut output) == 0;
    check(mounted, "slopbox mount mounts tmpfs");
    if mounted {
        check(
            run_capture(&df_mount_args, CAP, &mut output) == 0 && contains(&output, "/tmp/slopbox-mnt"),
            "slopbox df reports the tmpfs mount",
        );
        check(run_capture(&umount_args, CAP, &mut output) == 0, "slopbox umount unmounts tmpfs");
    }
    check(fs::rmdir(b"/tmp/slopbox-mnt").is_ok(), "slopbox umount leaves an empty mount point");

    check(fs::mkdir(b"/tmp/slopbox-mnt", 0o700).is_ok(), "slopbox mount creates a second mount point");
    let mounted = run_capture(&mount_strict_args, CAP, &mut output) == 0;
    check(mounted, "slopbox mount accepts strictatime");
    if mounted {
        check(
            run_capture(&umount_args, CAP, &mut output) == 0,
            "slopbox umount unmounts the second tmpfs",
        );
    }
    check(fs::rmdir(b"/tmp/slopbox-mnt").is_ok(), "slopbox umount leaves the second mount point empty");

    check(
        run_capture(&dmesg_args, CAP, &mut output) == 0
            && (contains(&output, "Linux version") || contains(&output, "Booting Linux"))
            && !contains(&output, "<6>"),
        "slopbox dmesg reads and strips kernel priorities",
    );
}

fn test_slopsh() {
    const CAP: usize = 4096;
    let mut output = Vec::new();

    check(
        run("/bin/slopsh", Some("-c"), Some("echo 'through PATH'; exit 7"), CAP, &mut output) == 7
            && output == b"through PATH\n",
        "Slopsh -c runs a Slopbox symlink and preserves exit status",
    );
    check(
        run("/bin/slopsh-smoke", Some("two words"), None, CAP, &mut output) == 19
            && contains(&output, "hello from Slopsh: [two words]\n")
            && contains(&output, "SLOPSH_SMOKE=hello from Slopsh\n")
            && !contains(&output, "greeting="),
        "Slopsh shebang, positional argument, local assignment and export",
    );
    check(
        run(
            "/bin/slopsh",
            Some("-c"),
            Some(concat!(
                "printf 'one\\ntwo\\n' | grep -F two >/tmp/slopsh-pipe;",
                " printf 'three\\n' >>/tmp/slopsh-pipe; cat </tmp/slopsh-pipe"
            )),
            CAP,
            &mut output,
        ) == 0
            && output == b"two\nthree\n",
        "Slopsh pipes Slopbox commands and redirects input, output and append",
    );
    check(
        run(
            "/bin/slopsh",
            Some("-c"),
            Some(concat!(
                "x=$(printf '%s' /bin/sl*box) &&\n",
                "  printf '%s|' \"$x\" /dev/con*le || printf failed"
            )),
            CAP,
            &mut output,
        ) == 0
            && output == b"/bin/slopbox|/dev/console|",
        "Slopsh globs, command substitution, && and || across lines",
    );
    check(
        run(
            "/bin/slopsh",
            Some("-c"),
            Some(concat!(
                "f() {\n",
                "  local dir=\"$1\"\n",
                "  cd \"$dir\" && for x in *; do\n",
                "    case $x in console) printf '%s:' \"$x\";; esac\n",
                "  done\n",
                "}\n",
                "f /dev; (cd /; printf '%s:' \"$PWD\")\n",
                "cat <<EOF\n$PWD $dir\nEOF"
            )),
            CAP,
            &mut output,
        ) == 0
            && output == b"console:/:/dev \n",
        "Slopsh functions, local, cd, for, case, subshell and here-document",
    );
    // As root, -r and -w pass on a mode 0 file but -x does not (access(2)).
    check(
        run(
            "/bin/slopsh",
            Some("-c"),
            Some(concat!(
                "printf '' >/tmp/slopsh-mode0 && chmod 0 /tmp/slopsh-mode0 &&\n",
                "[ -c /dev/console ] && [ -d /proc/1 ] && [ -x /bin/slopsh ] &&\n",
                "[ -r /tmp/slopsh-mode0 ] && [ -w /tmp/slopsh-mode0 ] &&\n",
                "! [ -x /tmp/slopsh-mode0 ] && ! [ -s /tmp/slopsh-mode0 ] &&\n",
                "true && ! false && test 3 -gt 2 && printf ok\n",
                "[ -b /dev/console ]; printf %s $?; [ a -eq 1 ] 2>/dev/null; printf %s $?"
            )),
            CAP,
            &mut output,
        ) == 0
            && output == b"ok12",
        "Slopsh true, false, test and [ on the booted system",
    );
    // Stage 5 acceptance criterion 10: set --, shift, eval, a prefix assignment,
    // ${x:-default} and $((...)), with the other #13 features, via a #! line.
    check(
        run("/bin/slopsh-posix", None, None, CAP, &mut output) == 0
            && output
                == concat!(
                    "2:two words|eval:three|GREETING=prefix|default:5|set-once|",
                    "name.tar.gz:/archive/name|2|/home/slop/bin|command|0027|",
                    "first+rest of line|a|bvalue|dot-missing|dot|set-eu|\n"
                )
                .as_bytes(),
        concat!(
            "Slopsh POSIX script: set --, shift, eval, prefix assignment, ${:-}, $((...)), ",
            "readonly, command, umask, read, getopts, ., set -eu from #!"
        ),
    );
}

fn test_nolog() {
    const CAP: usize = 4096;
    let mut output = Vec::new();

    check(
        fs::stat(b"/proc/self/stat").is_ok_and(|st| st.is_file()),
        "without sloplogd: /proc is mounted",
    );
    check(
        fs::stat(b"/run/slop/control.sock").is_ok_and(|st| st.is_socket()),
        "without sloplogd: the control socket exists",
    );
    check(
        fs::stat(b"/run/slop/log.sock").err() == Some(Errno::ENOENT),
        "without sloplogd: no journal socket exists",
    );
    check(
        fs::stat(b"/bin/sloplogd").err() == Some(Errno::ENOENT),
        "without sloplogd: the daemon binary is absent",
    );
    check(
        run("/bin/slopctl", Some("status"), Some("selftest"), CAP, &mut output) == 0
            && contains(&output, "state=running"),
        "without sloplogd: PID 1 supervises selftest",
    );
    check(
        run("/bin/slopctl", Some("list"), None, CAP, &mut output) == 0 && contains(&output, "selftest"),
        "without sloplogd: PID 1 serves the control socket",
    );
    // A clean failure is exit 1 with the connect message, not a crash or exec error.
    check(
        run("/bin/sloplog", Some("-u"), Some("selftest"), CAP, &mut output) == 1
            && contains(&output, "sloplog: cannot connect"),
        "without sloplogd: sloplog fails cleanly",
    );
    // flood wrote 80 KiB with no journal daemon, overflowing PID 1's 64 KiB queue:
    // the records are dropped, PID 1 does not block, and the oneshot completed.
    check(
        run("/bin/slopctl", Some("status"), Some("flood"), CAP, &mut output) == 0
            && contains(&output, "state=exited")
            && contains(&output, "exit=0\n"),
        "without sloplogd: a queue-overflowing oneshot completes",
    );
    // The logger unit points at the missing /bin/sloplogd with restart = always:
    // PID 1 records the failed exec (status 127 << 8) and keeps retrying.
    let mut settled = false;
    for _ in 0..30 {
        if run("/bin/slopctl", Some("status"), Some("logger"), CAP, &mut output) == 0
            && contains(&output, "state=restarting")
            && contains(&output, "exit=32512\n")
        {
            settled = true;
            break;
        }
        sleep_ms(100);
    }
    check(settled, "without sloplogd: the missing logger is being retried");
    check(
        run("/bin/slopctl", Some("list"), None, CAP, &mut output) == 0
            && contains(&output, "logger")
            && contains(&output, "flood"),
        "without sloplogd: PID 1 still answers after the overflow and failed execs",
    );
    check(
        run("/bin/slopbox", Some("echo"), Some("fallback"), CAP, &mut output) == 0
            && contains(&output, "fallback\n"),
        "without sloplogd: slopbox still runs",
    );
}

fn test_service_lifecycle() {
    const CAP: usize = 2048;
    let mut output = Vec::new();
    let slopctl = |command: &str, name: &str, output: &mut Vec<u8>| {
        run("/bin/slopctl", Some(command), Some(name), CAP, output)
    };

    check(slopctl("stop", "sleeper", &mut output) == 0, "slopctl stop sleeper succeeds");
    check(
        slopctl("status", "sleeper", &mut output) == 0 && contains(&output, "state=stopped"),
        "sleeper is stopped",
    );
    check(slopctl("start", "sleeper", &mut output) == 0, "slopctl start sleeper succeeds");
    check(
        slopctl("status", "sleeper", &mut output) == 0 && contains(&output, "state=running"),
        "sleeper is running again",
    );
    check(slopctl("restart", "sleeper", &mut output) == 0, "slopctl restart sleeper succeeds");
    check(
        slopctl("status", "sleeper", &mut output) == 0 && contains(&output, "state=running"),
        "sleeper is running after restart",
    );

    check(
        slopctl("stop", "dep-a", &mut output) == 0,
        "stopping a required unit cancels a restarting dependent",
    );
    check(
        slopctl("status", "dep-b", &mut output) == 0 && contains(&output, "state=stopped"),
        "the restarting dependent is stopped instead of restarted",
    );

    check(slopctl("stop", "stubborn", &mut output) == 0, "a service that ignores SIGTERM is stopped");
    check(
        slopctl("status", "stubborn", &mut output) == 0 && contains(&output, "state=stopped"),
        "the stubborn service is stopped",
    );

    check(slopctl("enable", "spare", &mut output) == 0, "slopctl enable creates the symlink");
    check(
        slopctl("status", "spare", &mut output) == 0 && contains(&output, "enabled=yes"),
        "spare is enabled",
    );
    check(slopctl("disable", "spare", &mut output) == 0, "slopctl disable removes the symlink");
    check(
        slopctl("status", "spare", &mut output) == 0 && contains(&output, "enabled=no"),
        "spare is disabled",
    );
}

fn test_journal() {
    const CAP: usize = 16384;
    let mut output = Vec::new();

    sleep_ms(2500);
    check(run("/bin/sloplog", Some("-u"), Some("hello"), CAP, &mut output) == 0, "sloplog queries hello");
    check(contains(&output, "hello: service output"), "the journal contains the oneshot output");
    check(
        run("/bin/sloplog", Some("-u"), Some("oneshot"), CAP, &mut output) == 0
            && contains(&output, "oneshot: done"),
        "the journal contains the second oneshot output",
    );
    check(
        run_capture(&[b"/bin/sloplog", b"-u", b"flood", b"-n", b"1"], CAP, &mut output) == 0
            && contains(&output, "flood:"),
        "the large oneshot output was drained",
    );
    check(
        run_capture(&[b"/bin/sloplog", b"-u", b"chatter", b"-n", b"1"], CAP, &mut output) == 0
            && contains(&output, "chatter: done"),
        "a busy service kept draining during the oneshot wait",
    );
    check(
        run("/bin/sloplog", Some("-u"), Some("slopinit"), CAP, &mut output) == 0
            && contains(&output, "reaped orphan"),
        "PID 1 reaped the orphan",
    );
    check(
        run("/bin/slopctl", Some("status"), Some("hang"), CAP, &mut output) == 0
            && contains(&output, "state=failed"),
        "a oneshot that exceeds start_timeout is failed",
    );
    check(
        run("/bin/slopctl", Some("start"), Some("hang"), CAP, &mut output) != 0,
        "slopctl start reports a start_timeout failure",
    );
    check(
        run("/bin/sloplog", Some("-u"), Some("slopinit"), CAP, &mut output) == 0
            && contains(&output, "start timed out"),
        "PID 1 reports the oneshot start timeout",
    );
    check(
        run_capture(&[b"/bin/sloplog", b"-u", b"flaky", b"-n", b"20"], CAP, &mut output) == 0,
        "sloplog queries the flaky service",
    );
    let attempts = count_occurrences(&output, "flaky: attempt");
    check(attempts >= 2, "the flaky service was restarted by PID 1");

    let follow_argv: [&[u8]; 4] = [b"/bin/sloplog", b"-f", b"-u", b"follow"];
    match start_capture(&follow_argv) {
        Some((follow_fd, follow_pid)) => {
            sleep_ms(500);
            check(
                run("/bin/slopctl", Some("start"), Some("follow"), CAP, &mut output) == 0,
                "slopctl starts the follow test service",
            );
            check(
                read_until(follow_fd, 4096, "follow: ready", 5000),
                "sloplog -f follows a new service record",
            );
            let _ = signal::kill(follow_pid, SIGTERM);
            while let Err(Errno::EINTR) = process::waitpid(follow_pid, 0) {}
            let _ = fd::close(follow_fd);
            check(
                run("/bin/slopctl", Some("stop"), Some("follow"), CAP, &mut output) == 0,
                "slopctl stops the follow test service",
            );
        }
        None => check(false, "sloplog -f starts"),
    }
}

/// The self-test mode the image was built with (empty for the default image).
fn read_mode() -> Vec<u8> {
    let mut mode = [0u8; 31];
    let Ok(file) = fd::open(b"/etc/slop/selftest-mode", O_RDONLY | O_CLOEXEC, 0) else {
        return Vec::new();
    };
    let got = fd::read(file, &mut mode);
    let _ = fd::close(file);
    let Ok(got) = got else { return Vec::new() };
    let mut mode = until_nul(&mode[..got]);
    while let Some(rest) = mode.strip_suffix(b"\n").or_else(|| mode.strip_suffix(b"\r")) {
        mode = rest;
    }
    mode.to_vec()
}

fn main() -> i32 {
    let mut output = Vec::new();

    println!("slopinit-selftest: start");
    let mode = read_mode();
    if mode == b"nolog" {
        test_nolog();
    } else {
        test_mounts_and_environment();
        test_slopbox();
        test_slopbox_tools();
        test_service_lifecycle();
        test_journal();
    }
    test_slopsh();
    let failures = FAILURES.with(|failures| *failures);
    if failures != 0 {
        println!("slopinit-selftest: FAIL ({failures} checks)");
    } else {
        println!("slopinit-selftest: PASS");
    }
    match mode.as_slice() {
        b"reboot" => {
            println!("slopinit-selftest: shutting down with slopctl reboot");
            let _ = run("/bin/slopctl", Some("reboot"), None, 256, &mut output);
        }
        b"sigterm" => {
            println!("slopinit-selftest: sending SIGTERM to PID 1");
            let _ = signal::kill(1, SIGTERM);
        }
        b"sigint" => {
            println!("slopinit-selftest: sending SIGINT to PID 1");
            let _ = signal::kill(1, SIGINT);
        }
        _ => {
            println!("slopinit-selftest: shutting down with slopctl poweroff");
            let _ = run("/bin/slopctl", Some("poweroff"), None, 256, &mut output);
        }
    }
    loop {
        sleep_ms(1000);
    }
}
