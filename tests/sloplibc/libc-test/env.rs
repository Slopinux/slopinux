//! Tests for the environment: `env::get`, `set` and `unset` (D-016).
//!
//! Runs after the startup checks, so it may change the environment; every name it
//! sets is removed again. On the host the environment is the script's controlled one;
//! as PID 1 it is the kernel's, so the tests only rely on the names they create.

use sloplibc::cstr::CStringArray;
use sloplibc::process::{self, WaitStatus};
use sloplibc::{env, Errno};

use crate::harness::{self, expect, fail_fmt, is_err};

fn count_env() -> usize {
    let mut n = 0;
    env::for_each(|_| n += 1);
    n
}

/// How many entries are exactly `entry`.
fn occurrences(entry: &[u8]) -> usize {
    let mut n = 0;
    env::for_each(|candidate| {
        if candidate == entry {
            n += 1;
        }
    });
    n
}

fn value_is(name: &[u8], want: &[u8]) -> bool {
    env::get(name).as_deref() == Some(want)
}

/// The `index`-th pointer of the environment array as `execve` would see it.
fn raw_entry(index: usize) -> *const u8 {
    let array = env::environ();
    if array.is_null() {
        return core::ptr::null();
    }
    // SAFETY: the callers only ask for an index up to the array's terminator.
    unsafe { *array.add(index) }
}

fn test_get() {
    if !harness::is_init() {
        expect(value_is(b"SLOP_TEST_ENV", b"ok"), "get finds an initial variable");
        expect(env::is_set(b"SLOP_TEST_ENV"), "is_set finds an initial variable");
        expect(env::get(b"SLOP_TEST").is_none(), "get does not match a prefix of a name");
        expect(!env::is_set(b"SLOP_TEST"), "is_set does not match a prefix of a name");
        expect(env::get(b"SLOP_TEST_ENVX").is_none(), "get does not match a longer name");
    }
    expect(env::get(b"SLOP_NO_SUCH_VARIABLE").is_none(), "get of a missing name is None");
    expect(!env::is_set(b"SLOP_NO_SUCH_VARIABLE"), "is_set of a missing name is false");
    expect(env::get(b"").is_none() && !env::is_set(b""), "get of an empty name is None");
    expect(
        env::get(b"SLOP_TEST_ENV=ok").is_none() && !env::is_set(b"SLOP_TEST_ENV=ok"),
        "get of a name with '=' is None",
    );
    expect(
        env::get(b"SLOP_TEST_ENV\0").is_none() && !env::is_set(b"SLOP_TEST_ENV\0"),
        "get of a name with a NUL byte is None",
    );
}

/// The name of the `i`-th of the 200 variables of the growth test.
fn many_name(i: usize) -> [u8; 13] {
    let mut name = *b"SLOP_MANY_AA0";
    name[10] = b'A' + (i / 26 % 26) as u8;
    name[11] = b'A' + (i % 26) as u8;
    name[12] = b'0' + (i / 100) as u8;
    name
}

fn test_set() {
    let before = count_env();
    let first = raw_entry(0);

    expect(env::set(b"SLOP_NEW", b"one", true).is_ok(), "set adds a variable");
    expect(value_is(b"SLOP_NEW", b"one"), "get sees the added variable");
    expect(env::is_set(b"SLOP_NEW"), "is_set sees the added variable");
    expect(count_env() == before + 1, "set adds exactly one entry");
    expect(occurrences(b"SLOP_NEW=one") == 1, "the environment holds NAME=value");
    expect(raw_entry(before + 1).is_null(), "the array stays NULL-terminated");
    if before != 0 {
        expect(raw_entry(0) == first, "set keeps the original strings");
    }
    // SAFETY: the entry was just counted, so it is a live NUL-terminated string.
    let raw_new = unsafe { sloplibc::cstr::bytes_from_ptr(raw_entry(before)) };
    expect(raw_new == b"SLOP_NEW=one", "the new entry is NUL-terminated at the end of the array");

    expect(env::set(b"SLOP_NEW", b"two", false).is_ok(), "set without overwrite succeeds");
    expect(value_is(b"SLOP_NEW", b"one"), "set without overwrite keeps the value");
    expect(env::set(b"SLOP_NEW", b"three", true).is_ok(), "set with overwrite succeeds");
    expect(value_is(b"SLOP_NEW", b"three"), "set with overwrite replaces the value");
    expect(count_env() == before + 1, "replacing does not add an entry");

    expect(env::set(b"SLOP_EMPTY", b"", true).is_ok(), "set with an empty value");
    expect(value_is(b"SLOP_EMPTY", b""), "an empty value is set, not removed");
    expect(env::is_set(b"SLOP_EMPTY"), "a variable with an empty value is set");
    expect(env::set(b"SLOP_EQ", b"a=b=c", true).is_ok(), "set with '=' in the value");
    expect(value_is(b"SLOP_EQ", b"a=b=c"), "a value may contain '='");
    expect(env::set(b"SLOP_ABSENT", b"v", false).is_ok(), "set without overwrite adds");
    expect(value_is(b"SLOP_ABSENT", b"v"), "set without overwrite added the missing name");
    expect(env::unset(b"SLOP_ABSENT").is_ok(), "unset the name added without overwrite");

    if !harness::is_init() {
        expect(env::set(b"SLOP_SECOND", b"changed", true).is_ok(), "set replaces an initial variable");
        expect(value_is(b"SLOP_SECOND", b"changed"), "the initial variable is replaced");
        expect(env::set(b"SLOP_SECOND", b"yes", true).is_ok(), "set restores the initial value");
    }

    // Growth: many variables force the managed array to be reallocated.
    {
        let mut ok = true;

        for i in 0..200 {
            let name = many_name(i);
            ok &= env::set(&name, &name, true).is_ok();
        }
        expect(ok, "set of 200 variables");
        expect(count_env() == before + 3 + 200, "all 200 variables are present");
        expect(value_is(b"SLOP_NEW", b"three"), "earlier variables survive growth");
        expect(
            (0..200).all(|i| value_is(&many_name(i), &many_name(i))),
            "every one of the 200 variables has its value",
        );
        expect(env::vars().len() == before + 3 + 200, "vars copies every entry");
        for i in 0..200 {
            let name = many_name(i);
            ok &= env::unset(&name).is_ok() && env::get(&name).is_none();
        }
        expect(ok, "unset of 200 variables");
    }

    // Replacing one variable many times frees each old string (the debug allocator
    // would report a double free or a write after free).
    {
        let mut ok = true;

        for i in 0..1000 {
            let value: &[u8] = if i & 1 != 0 { b"odd" } else { b"even" };
            ok &= env::set(b"SLOP_NEW", value, true).is_ok();
        }
        expect(ok && value_is(b"SLOP_NEW", b"odd"), "1000 replacements");
    }

    expect(
        env::unset(b"SLOP_NEW").is_ok() && env::get(b"SLOP_NEW").is_none(),
        "unset removes",
    );
    expect(env::unset(b"SLOP_NEW").is_ok(), "unset of a missing name succeeds");
    expect(
        env::unset(b"SLOP_EMPTY").is_ok() && env::unset(b"SLOP_EQ").is_ok(),
        "unset the rest",
    );
    expect(count_env() == before, "the environment is back to its size");
    expect(raw_entry(before).is_null(), "the array is NULL-terminated after the removals");
}

fn test_errors() {
    let before = count_env();

    expect(is_err(env::set(b"", b"x", true), Errno::EINVAL), "set of an empty name fails with EINVAL");
    expect(
        is_err(env::set(b"A=B", b"x", true), Errno::EINVAL),
        "set of a name with '=' fails with EINVAL",
    );
    expect(
        is_err(env::set(b"A\0B", b"x", true), Errno::EINVAL),
        "set of a name with a NUL byte fails with EINVAL",
    );
    expect(
        is_err(env::set(b"SLOP_NULVAL", b"a\0b", true), Errno::EINVAL),
        "set of a value with a NUL byte fails with EINVAL",
    );
    expect(is_err(env::unset(b""), Errno::EINVAL), "unset of an empty name fails with EINVAL");
    expect(
        is_err(env::unset(b"A=B"), Errno::EINVAL),
        "unset of a name with '=' fails with EINVAL",
    );
    expect(
        is_err(env::unset(b"A\0"), Errno::EINVAL),
        "unset of a name with a NUL byte fails with EINVAL",
    );
    expect(count_env() == before, "failed calls change nothing");
}

/// Runs in a child that [`test_duplicates`] starts with exactly the environment
/// `SLOP_DUP=1 SLOP_KEEP=k SLOP_DUP=2`: `unset` must remove every duplicate, in the
/// kernel's own array, and the first `set` must move the environment to an array
/// sloplibc owns. Returns 0, or the number of the first failed step.
pub fn duplicate_mode() -> i32 {
    let initial = env::environ();

    if count_env() != 3 || !value_is(b"SLOP_DUP", b"1") {
        return 1;
    }
    if env::unset(b"SLOP_DUP").is_err() {
        return 2;
    }
    if env::environ() != initial
        || count_env() != 1
        || occurrences(b"SLOP_KEEP=k") != 1
        || env::is_set(b"SLOP_DUP")
        || !raw_entry(1).is_null()
    {
        return 3;
    }
    if env::set(b"SLOP_ADD", b"x", true).is_err() {
        return 4;
    }
    if env::environ() == initial
        || count_env() != 2
        || !value_is(b"SLOP_KEEP", b"k")
        || !value_is(b"SLOP_ADD", b"x")
    {
        return 5;
    }
    if env::unset(b"SLOP_ADD").is_err() || count_env() != 1 || !value_is(b"SLOP_KEEP", b"k") {
        return 6;
    }
    if env::unset(b"SLOP_KEEP").is_err() || count_env() != 0 || !raw_entry(0).is_null() {
        return 7;
    }
    if env::set(b"SLOP_LAST", b"z", true).is_err() || !value_is(b"SLOP_LAST", b"z") {
        return 8;
    }
    0
}

/// An environment can name a variable twice; only a new process can start with one,
/// so the checks run in a child (see [`duplicate_mode`]). This is also the one place
/// where `execve` succeeds in this test program, with an explicit argument vector
/// and environment.
fn test_duplicates() {
    let program: &[u8] = if harness::is_init() { b"/init" } else { b"/proc/self/exe" };
    let argv = CStringArray::from_slices(&[program, b"slop-env-duplicates"]);
    let envp = CStringArray::from_slices(&[b"SLOP_DUP=1", b"SLOP_KEEP=k", b"SLOP_DUP=2"]);
    let (Ok(argv), Ok(envp)) = (argv, envp) else {
        expect(false, "build the argument vector and environment for the duplicate test");
        return;
    };

    match process::fork() {
        Ok(0) => {
            let _ = process::execve(program, &argv, &envp);
            process::_exit(100)
        }
        Ok(pid) => {
            let status = match process::waitpid(pid, 0) {
                Ok((reaped, status)) if reaped == pid => status,
                _ => WaitStatus(-1),
            };
            if !status.exited() || status.exit_status() != 0 {
                fail_fmt(format_args!(
                    "duplicate environment entries in a new process (wait status {:#x}; the \
                     exit code names the failed step, 100 is a failed execve)",
                    status.0
                ));
            }
        }
        Err(_) => expect(false, "fork for the duplicate environment test"),
    }
}

/// Under the low RLIMIT_AS run: with the heap exhausted, `set` fails with `ENOMEM`
/// and leaves the environment alone.
fn test_enomem() {
    if !harness::malloc_limited() {
        return;
    }
    let mut args = CStringArray::new();
    expect(args.push(b"before").is_ok(), "push before the heap is exhausted");

    let hog = harness::exhaust_heap(16);
    let before = count_env();
    expect(
        is_err(env::set(b"SLOP_NOMEM", b"value", true), Errno::ENOMEM),
        "set with no memory fails with ENOMEM",
    );
    expect(
        !env::is_set(b"SLOP_NOMEM") && count_env() == before,
        "a failed set changes nothing",
    );
    expect(
        is_err(args.push(b"an argument that needs a new allocation"), Errno::ENOMEM),
        "CStringArray::push with no memory fails with ENOMEM",
    );
    expect(
        args.len() == 1 && args.get(0) == Some(b"before"),
        "a failed push leaves the array alone",
    );
    harness::release_heap(hog);

    expect(env::set(b"SLOP_NOMEM", b"value", true).is_ok(), "set works again after memory is freed");
    expect(env::unset(b"SLOP_NOMEM").is_ok(), "unset after the ENOMEM test");
    expect(args.push(b"after").is_ok() && args.len() == 2, "push works again after memory is freed");
}

pub fn run() {
    test_get();
    test_set();
    test_errors();
    test_duplicates();
    test_enomem();
}
