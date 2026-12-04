//! Host unit tests for the slopinit unit parser and dependency ordering (D-019).
//! Run in a fresh directory: the test creates its own available/ and enabled/ trees.

#![no_std]
#![no_main]

extern crate alloc;

use alloc::vec::Vec;

use sloplibc::bytes::Lossy;
use sloplibc::fd::{self, O_CLOEXEC, O_CREAT, O_TRUNC, O_WRONLY};
use sloplibc::fs;
use sloplibc::global::Global;
use sloplibc::{eprintln, println};

// slopinit's own modules. The test uses only part of them (the rest serves PID 1),
// so unused items are expected here.
#[allow(dead_code)]
#[path = "../../slopinit/src/service.rs"]
mod service;
#[allow(dead_code)]
#[path = "../../slopinit/src/text.rs"]
mod text;
#[allow(dead_code)]
#[path = "../../slopinit/src/util.rs"]
mod util;

use service::{Console, RestartPolicy, Service, ServiceState, ServiceTable, ServiceType, MAX_SERVICES};

sloplibc::entry!(main);

const AVAILABLE: &[u8] = b"slopinit-unit-available";
const ENABLED: &[u8] = b"slopinit-unit-enabled";

struct Counts {
    failures: u32,
    checks: u32,
}

static COUNTS: Global<Counts> = Global::new(Counts { failures: 0, checks: 0 });

/// The table under test. It is about a megabyte, so it is a static, as in slopinit.
static TABLE: Global<ServiceTable> = Global::new(ServiceTable::EMPTY);

fn check(condition: bool, what: &str) {
    COUNTS.with(|counts| {
        counts.checks += 1;
        if !condition {
            counts.failures += 1;
        }
    });
    if condition {
        println!("slopinit-test: PASS: {what}");
    } else {
        eprintln!("slopinit-test: FAIL: {what}");
    }
}

/// `directory/file` as one path.
fn join(directory: &[u8], file: &[u8]) -> Vec<u8> {
    [directory, b"/", file].concat()
}

fn write_text(directory: &[u8], file: &[u8], text: &[u8]) {
    let path = join(directory, file);
    let fd = match fd::open(&path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0o600) {
        Ok(fd) => fd,
        Err(error) => {
            eprintln!("slopinit-test: cannot create {}: errno {}", Lossy(&path), error.raw());
            return;
        }
    };
    if fd::write(fd, text) != Ok(text.len()) {
        eprintln!("slopinit-test: cannot write {}", Lossy(&path));
    }
    let _ = fd::close(fd);
}

fn clear_tree() {
    const UNITS: [&[u8]; 11] = [
        b"alpha.conf",
        b"beta.conf",
        b"gamma.conf",
        b"bad.conf",
        b"cycle-a.conf",
        b"cycle-b.conf",
        b"missing.conf",
        b"oneshot-restart.conf",
        b"simple-timeout.conf",
        b"oneshot-console.conf",
        b"bad-console.conf",
    ];
    const LINKS: [&[u8]; 3] = [b"alpha.conf", b"beta.conf", b"gamma.conf"];

    for unit in UNITS {
        let _ = fs::unlink(&join(AVAILABLE, unit));
    }
    for link in LINKS {
        let _ = fs::unlink(&join(ENABLED, link));
    }
    let _ = fs::rmdir(AVAILABLE);
    let _ = fs::rmdir(ENABLED);
}

fn make_tree() {
    let _ = fs::mkdir(AVAILABLE, 0o755);
    let _ = fs::mkdir(ENABLED, 0o755);
}

fn link_unit(name: &[u8]) {
    let target = [b"../available/", name, b".conf"].concat();
    let path = [ENABLED, b"/", name, b".conf"].concat();
    let _ = fs::unlink(&path);
    if let Err(error) = fs::symlink(&target, &path) {
        eprintln!("slopinit-test: symlink {} failed: errno {}", Lossy(&path), error.raw());
    }
}

fn test_valid_units() {
    let mut table = TABLE.borrow_mut();
    let table = &mut *table;
    let mut order = [0usize; MAX_SERVICES];

    clear_tree();
    make_tree();
    write_text(
        AVAILABLE,
        b"alpha.conf",
        b"# alpha\n\
          description = Alpha service\n\
          exec = /bin/alpha\n\
          arg = --one\n\
          arg = two words\n\
          type = simple\n\
          restart = always\n\
          restart_delay = 2\n\
          stop_timeout = 7\n\
          after = beta\n\
          requires = beta\n\
          console = no\n",
    );
    write_text(
        AVAILABLE,
        b"beta.conf",
        b"exec = /bin/beta\n\
          type = oneshot\n\
          start_timeout = 3\n",
    );
    link_unit(b"alpha");
    link_unit(b"beta");

    let count = table.load(AVAILABLE, ENABLED);
    check(count == Some(2), "two units load");
    check(table.log.errors == 0, "valid units have no errors");
    check(table.services[0].name.as_bytes() == b"alpha", "units are sorted (alpha)");
    check(table.services[1].name.as_bytes() == b"beta", "units are sorted (beta)");

    let index = table.find(b"alpha");
    check(index == Some(0), "service_find finds alpha");
    if let Some(index) = index {
        let svc = &table.services[index];
        let argv = svc.argv();

        check(svc.enabled, "alpha is enabled by its symlink");
        check(svc.description.as_bytes() == b"Alpha service", "description is parsed");
        check(svc.exec.as_bytes() == b"/bin/alpha", "exec is parsed");
        check(svc.arg_count == 2, "two args are parsed");
        check(svc.args[1].as_bytes() == b"two words", "an arg keeps its spaces");
        check(
            argv[0] == svc.exec.as_ptr() && argv[1] == svc.args[0].as_ptr() && argv[3].is_null(),
            "argv is built from exec and args",
        );
        check(svc.kind == ServiceType::Simple, "simple type");
        check(svc.restart == RestartPolicy::Always, "restart policy");
        check(svc.restart_delay_ms == 2000, "restart_delay seconds to ms");
        check(svc.stop_timeout_ms == 7000, "stop_timeout seconds to ms");
        check(svc.after.iter().count() == 1 && svc.after.get(0) == Some(b"beta".as_slice()), "after is parsed");
        check(
            svc.requires.iter().count() == 1 && svc.requires.get(0) == Some(b"beta".as_slice()),
            "requires is parsed",
        );
        check(svc.console == Console::No, "console=no is parsed");
    }
    if let Some(index) = table.find(b"beta") {
        check(table.services[index].kind == ServiceType::Oneshot, "oneshot type");
        check(table.services[index].restart == RestartPolicy::No, "oneshot defaults to restart=no");
        check(table.services[index].start_timeout_ms == 3000, "start_timeout seconds to ms");
    }

    let count = table.order(&mut order);
    check(count == 2, "both units order");
    check(
        table.find(table.services[order[0]].name.as_bytes()).is_some()
            && table.services[order[0]].name.as_bytes() == b"beta",
        "requires/after puts beta before alpha",
    );
    check(table.services[order[1]].name.as_bytes() == b"alpha", "alpha comes second");
}

/// The unit called `name`, if it was loaded.
fn unit<'a>(table: &'a ServiceTable, name: &[u8]) -> Option<&'a Service> {
    table.find(name).map(|index| &table.services[index])
}

fn test_disabled_and_invalid() {
    let mut table = TABLE.borrow_mut();
    let table = &mut *table;
    let mut order = [0usize; MAX_SERVICES];

    clear_tree();
    make_tree();
    write_text(AVAILABLE, b"alpha.conf", b"exec = /bin/alpha\n");
    write_text(AVAILABLE, b"gamma.conf", b"exec = /bin/gamma\n");
    write_text(AVAILABLE, b"bad.conf", b"exec = relative/path\n");
    write_text(AVAILABLE, b"missing.conf", b"exec = /bin/missing\nrequires = nowhere\n");
    write_text(
        AVAILABLE,
        b"oneshot-restart.conf",
        b"exec = /bin/oneshot\ntype = oneshot\nrestart = always\n",
    );
    write_text(
        AVAILABLE,
        b"simple-timeout.conf",
        b"exec = /bin/simple\ntype = simple\nstart_timeout = 1\n",
    );
    write_text(
        AVAILABLE,
        b"oneshot-console.conf",
        b"exec = /bin/oneshot\ntype = oneshot\nconsole = interactive\n",
    );
    write_text(AVAILABLE, b"bad-console.conf", b"exec = /bin/simple\nconsole = maybe\n");
    link_unit(b"alpha");

    let count = table.load(AVAILABLE, ENABLED);
    check(count == Some(8), "all available units load, even invalid ones");
    let _ = table.order(&mut order);
    check(table.log.errors >= 6, "invalid units are reported");
    check(unit(table, b"alpha").is_some_and(|svc| svc.enabled), "alpha enabled");
    check(unit(table, b"gamma").is_some_and(|svc| !svc.enabled), "gamma disabled");
    check(
        unit(table, b"bad").is_some_and(|svc| svc.config_error),
        "a relative exec marks the unit invalid",
    );
    check(
        unit(table, b"missing").is_some_and(|svc| svc.config_error),
        "an unknown requires marks the unit invalid",
    );
    check(
        unit(table, b"oneshot-restart").is_some_and(|svc| svc.config_error),
        "a oneshot with restart=always is invalid",
    );
    check(
        unit(table, b"simple-timeout").is_some_and(|svc| svc.config_error),
        "start_timeout on a simple unit is invalid",
    );
    check(
        unit(table, b"oneshot-console").is_some_and(|svc| svc.config_error),
        "console=interactive on a oneshot is invalid",
    );
    check(
        unit(table, b"bad-console").is_some_and(|svc| svc.config_error),
        "an unknown console value is invalid",
    );

    // A broken enabled link must not enable the unit.
    clear_tree();
    make_tree();
    write_text(AVAILABLE, b"alpha.conf", b"exec = /bin/alpha\n");
    write_text(AVAILABLE, b"beta.conf", b"exec = /bin/beta\n");
    let _ = fs::symlink(b"../available/beta.conf", &join(ENABLED, b"alpha.conf"));
    let count = table.load(AVAILABLE, ENABLED);
    check(count == Some(2), "broken enabled link still loads available units");
    check(
        unit(table, b"alpha").is_some_and(|svc| !svc.enabled),
        "a wrong enabled target does not enable the unit",
    );
    check(table.log.errors > 0, "a wrong enabled target is reported");

    // A cycle is detected and excluded from the order.
    clear_tree();
    make_tree();
    write_text(AVAILABLE, b"cycle-a.conf", b"exec = /bin/a\nafter = cycle-b\n");
    write_text(AVAILABLE, b"cycle-b.conf", b"exec = /bin/b\nafter = cycle-a\n");
    let count = table.load(AVAILABLE, ENABLED);
    check(count == Some(2), "cycle units load");
    let ordered = table.order(&mut order);
    check(ordered == 0, "a two-unit cycle has no order");
    check(table.services[0].cycle && table.services[1].cycle, "every unit in the cycle is marked");
    check(table.log.errors > 0, "the cycle is reported");
}

fn test_interactive_console() {
    let mut table = TABLE.borrow_mut();

    clear_tree();
    make_tree();
    write_text(
        AVAILABLE,
        b"gamma.conf",
        b"exec = /bin/slopsh\nrestart = always\nconsole = interactive\n",
    );
    let _ = table.load(AVAILABLE, ENABLED);
    let parsed = table.find(b"gamma").is_some_and(|index| {
        table.services[index].console == Console::Interactive && !table.services[index].config_error
    });
    check(
        parsed && table.log.errors == 0,
        "console=interactive is parsed for a simple unit",
    );
}

fn test_missing_directories() {
    let mut table = TABLE.borrow_mut();

    clear_tree();
    check(table.load(AVAILABLE, ENABLED) == Some(0), "missing directories load zero units");
    check(table.log.errors == 0, "missing directories are not an error");
}

fn test_state_names() {
    check(ServiceState::Running.name() == "running", "state name running");
    check(ServiceState::Failed.name() == "failed", "state name failed");
    check(ServiceState::Restarting.name() == "restarting", "state name restarting");
}

fn main() -> i32 {
    test_valid_units();
    test_disabled_and_invalid();
    test_interactive_console();
    test_missing_directories();
    test_state_names();
    clear_tree();
    let (failures, checks) = COUNTS.with(|counts| (counts.failures, counts.checks));
    if failures != 0 {
        eprintln!("slopinit-test: FAIL ({failures} of {checks} checks)");
        return 1;
    }
    println!("slopinit-test: PASS ({checks} checks)");
    0
}
