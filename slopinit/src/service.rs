//! Service unit parsing and dependency ordering (D-019). Units are plain
//! `key = value` files under `available/`; a symlink under `enabled/` selects the boot
//! set. No shell, no systemd syntax, no environment expansion.
//!
//! Everything here is fixed-size: a table of [`MAX_SERVICES`] units whose strings are
//! [`Text`] buffers. Unit files are untrusted input; nothing in this module allocates
//! or indexes with a value taken from one.

use sloplibc::errno::Errno;
use sloplibc::fd::Fd;
use sloplibc::fs::{self, ReadDir};
use sloplibc::process::Pid;

use crate::text::{put, tokens, trim, until_nul, Text};
use crate::util;

pub const MAX_SERVICES: usize = 64;
pub const NAME_MAX: usize = 64;
pub const PATH_MAX: usize = 256;
pub const ARG_MAX: usize = 32;
pub const DEP_MAX: usize = 16;
pub const DESC_MAX: usize = 128;
pub const LINE_MAX: usize = 2048;

/// Largest unit file, terminator included.
const UNIT_CAP: usize = 65536;

// The discriminant of the first variant of each enum below is 0 so that an all-zero
// table is valid and can live in `.bss` (see `ServiceTable::EMPTY`).

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ServiceType {
    Simple,
    Oneshot,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum RestartPolicy {
    No,
    OnFailure,
    Always,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum ServiceState {
    Stopped,
    Starting,
    Running,
    Stopping,
    Exited,
    Failed,
    Restarting,
}

impl ServiceState {
    pub fn name(self) -> &'static str {
        match self {
            ServiceState::Stopped => "stopped",
            ServiceState::Starting => "starting",
            ServiceState::Running => "running",
            ServiceState::Stopping => "stopping",
            ServiceState::Exited => "exited",
            ServiceState::Failed => "failed",
            ServiceState::Restarting => "restarting",
        }
    }
}

/// Where a service's output goes.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Console {
    /// Output goes to the journal only.
    No,
    /// Output goes to the journal and is echoed to the console.
    Yes,
    /// stdin, stdout and stderr are the console itself, which becomes the service's
    /// controlling terminal (simple units only; output is not journaled).
    Interactive,
}

/// A list of unit names from an `after` or `requires` key.
pub struct Deps {
    names: [Text<NAME_MAX>; DEP_MAX],
    count: usize,
}

impl Deps {
    const EMPTY: Deps = Deps { names: [Text::EMPTY; DEP_MAX], count: 0 };

    pub fn len(&self) -> usize {
        self.count
    }

    pub fn iter(&self) -> impl Iterator<Item = &[u8]> {
        self.names.iter().take(self.count).map(|name| name.as_bytes())
    }

    pub fn get(&self, index: usize) -> Option<&[u8]> {
        self.iter().nth(index)
    }

    pub fn contains(&self, name: &[u8]) -> bool {
        self.iter().any(|dep| dep == name)
    }

    /// Adds `name` unless it is already listed. Fails for an invalid name or a full
    /// list.
    fn add(&mut self, name: &[u8]) -> Result<(), ()> {
        if !util::valid_name(name) {
            return Err(());
        }
        if self.contains(name) {
            return Ok(());
        }
        let slot = self.names.get_mut(self.count).ok_or(())?;
        slot.set(name);
        self.count = self.count.saturating_add(1);
        Ok(())
    }

    /// Adds every name of a list separated by spaces, commas or tabs. Names before
    /// an invalid one stay added.
    fn parse(&mut self, value: &[u8]) -> Result<(), ()> {
        for token in tokens(value, b" ,\t") {
            self.add(token)?;
        }
        Ok(())
    }
}

/// One unit: its configuration and its run-time state.
pub struct Service {
    pub name: Text<NAME_MAX>,
    pub description: Text<DESC_MAX>,
    pub exec: Text<PATH_MAX>,
    pub args: [Text<PATH_MAX>; ARG_MAX],
    pub arg_count: usize,
    pub workdir: Text<PATH_MAX>,
    pub kind: ServiceType,
    pub restart: RestartPolicy,
    pub restart_delay_ms: u32,
    pub stop_timeout_ms: u32,
    pub start_timeout_ms: u32,
    pub after: Deps,
    pub requires: Deps,
    pub enabled: bool,
    pub config_error: bool,
    pub cycle: bool,
    pub console: Console,
    pub state: ServiceState,
    /// The running process, or 0.
    pub pid: Pid,
    /// The raw wait status of the last process.
    pub exit_status: i32,
    pub manual_stop: bool,
    pub start_time_ms: u64,
    pub restart_at_ms: u64,
    pub restart_attempts: u32,
    /// Read ends of the output pipes, or -1.
    pub out_fd: Fd,
    pub err_fd: Fd,
    /// Output received so far that does not end in a newline yet.
    pub out_line: [u8; LINE_MAX],
    pub out_len: usize,
    pub err_line: [u8; LINE_MAX],
    pub err_len: usize,
}

impl Service {
    /// All-zero placeholder for unused table slots; [`Service::init`] makes a slot a
    /// real unit.
    const EMPTY: Service = Service {
        name: Text::EMPTY,
        description: Text::EMPTY,
        exec: Text::EMPTY,
        args: [Text::EMPTY; ARG_MAX],
        arg_count: 0,
        workdir: Text::EMPTY,
        kind: ServiceType::Simple,
        restart: RestartPolicy::No,
        restart_delay_ms: 0,
        stop_timeout_ms: 0,
        start_timeout_ms: 0,
        after: Deps::EMPTY,
        requires: Deps::EMPTY,
        enabled: false,
        config_error: false,
        cycle: false,
        console: Console::No,
        state: ServiceState::Stopped,
        pid: 0,
        exit_status: 0,
        manual_stop: false,
        start_time_ms: 0,
        restart_at_ms: 0,
        restart_attempts: 0,
        out_fd: 0,
        err_fd: 0,
        out_line: [0; LINE_MAX],
        out_len: 0,
        err_line: [0; LINE_MAX],
        err_len: 0,
    };

    /// Resets the slot to a unit called `name` with the default settings. Every field
    /// is written, so whatever the slot held before is gone.
    fn init(&mut self, name: &[u8]) {
        self.name.set(name);
        self.description.clear();
        self.exec.clear();
        self.arg_count = 0;
        self.workdir.set(b"/");
        self.kind = ServiceType::Simple;
        self.restart = RestartPolicy::OnFailure;
        self.restart_delay_ms = 1000;
        self.stop_timeout_ms = 5000;
        self.start_timeout_ms = 0;
        self.after.count = 0;
        self.requires.count = 0;
        self.enabled = false;
        self.config_error = false;
        self.cycle = false;
        self.console = Console::Yes;
        self.state = ServiceState::Stopped;
        self.pid = 0;
        self.exit_status = 0;
        self.manual_stop = false;
        self.start_time_ms = 0;
        self.restart_at_ms = 0;
        self.restart_attempts = 0;
        self.out_fd = -1;
        self.err_fd = -1;
        self.out_len = 0;
        self.err_len = 0;
    }

    /// The unit's arguments (without the program path).
    pub fn args(&self) -> impl Iterator<Item = &Text<PATH_MAX>> {
        self.args.iter().take(self.arg_count)
    }

    /// The `argv` array for `execve`: the program path, the arguments and a null
    /// pointer. The pointers refer to this unit's buffers, so the array is valid only
    /// while the unit is neither moved nor changed.
    pub fn argv(&self) -> [*const u8; ARG_MAX + 2] {
        let mut argv = [core::ptr::null(); ARG_MAX + 2];
        let pointers = core::iter::once(self.exec.as_ptr()).chain(self.args().map(Text::as_ptr));
        // At most ARG_MAX + 1 pointers are written, so the last slot stays null.
        for (slot, pointer) in argv.iter_mut().zip(pointers) {
            *slot = pointer;
        }
        argv
    }
}

/// Configuration errors found while loading: how many, and the text of the last one.
pub struct ErrorLog {
    pub last_error: Text<{ PATH_MAX + 128 }>,
    pub errors: u32,
}

impl ErrorLog {
    /// Starts a new error message; the caller writes it with `put!`.
    fn begin(&mut self) -> &mut Text<{ PATH_MAX + 128 }> {
        self.errors = self.errors.saturating_add(1);
        self.last_error.clear();
        &mut self.last_error
    }
}

/// Records one configuration error: `error!(log, path, ": cannot read")`.
macro_rules! error {
    ($log:expr, $($piece:expr),+ $(,)?) => {{
        let message = $log.begin();
        put!(*message, $($piece),+);
    }};
}

pub struct ServiceTable {
    /// The units, sorted by name. Only the first `count` are meaningful.
    pub services: [Service; MAX_SERVICES],
    /// Number of units; never more than [`MAX_SERVICES`].
    pub count: usize,
    pub log: ErrorLog,
}

impl ServiceTable {
    /// An empty table. It is all zero bytes: a `static` holding it costs no space in
    /// the binary.
    pub const EMPTY: ServiceTable = ServiceTable {
        services: [Service::EMPTY; MAX_SERVICES],
        count: 0,
        log: ErrorLog { last_error: Text::EMPTY, errors: 0 },
    };

    /// The loaded units.
    pub fn units(&self) -> &[Service] {
        self.services.get(..self.count).unwrap_or(&[])
    }

    /// Index of the unit called `name`.
    pub fn find(&self, name: &[u8]) -> Option<usize> {
        self.units().iter().position(|svc| svc.name.as_bytes() == name)
    }

    /// Loads the units in the directory `available` and marks those linked from the
    /// directory `enabled`. Returns the number of units, or `None` when a directory
    /// itself cannot be read. Errors in single units are counted in `log.errors`,
    /// with the last one in `log.last_error`.
    pub fn load(&mut self, available: &[u8], enabled: &[u8]) -> Option<usize> {
        self.count = 0;
        self.log.errors = 0;
        self.log.last_error.clear();

        let mut complete = self.load_available(available).is_ok();
        self.sort();
        if self.load_enabled(enabled).is_err() {
            complete = false;
        }
        complete.then_some(self.count)
    }

    fn add_unit(&mut self, name: &[u8], path: &[u8]) {
        if self.count >= MAX_SERVICES {
            error!(self.log, "too many services (max ", MAX_SERVICES, ")");
            return;
        }
        if self.find(name).is_some() {
            error!(self.log, path, ": duplicate service name");
            return;
        }
        let Some(svc) = self.services.get_mut(self.count) else { return };
        self.count = self.count.saturating_add(1);
        svc.init(name);
        if parse_unit(svc, path, &mut self.log).is_err() {
            svc.config_error = true;
        }
    }

    fn load_available(&mut self, directory: &[u8]) -> Result<(), ()> {
        let mut dir = match ReadDir::open(directory) {
            Ok(dir) => dir,
            Err(Errno::ENOENT) => return Ok(()),
            Err(error) => {
                error!(self.log, directory, ": cannot open: errno ", error.raw());
                return Err(());
            }
        };
        // A read error ends the listing, as the end of the directory does.
        while let Ok(Some(entry)) = dir.next_entry() {
            let Some(stem) = unit_stem(entry.name) else { continue };
            if stem.len() >= NAME_MAX {
                error!(self.log, entry.name, ": invalid unit file name");
                continue;
            }
            if !util::valid_name(stem) {
                error!(self.log, stem, ": invalid service name");
                continue;
            }
            let mut path = Text::<PATH_MAX>::new();
            put!(path, directory, "/", entry.name);
            if path.truncated() {
                error!(self.log, entry.name, ": path too long");
                continue;
            }
            self.add_unit(stem, path.as_bytes());
        }
        Ok(())
    }

    /// Sorts the units by name (an insertion sort: the table is small and a unit is
    /// large, so each one is moved into place with a single rotation).
    fn sort(&mut self) {
        for i in 1..self.count {
            let Some(current) = self.services.get(i) else { break };
            let key = current.name;
            let position = self
                .services
                .iter()
                .take(i)
                .rposition(|svc| svc.name.as_bytes() <= key.as_bytes())
                .map_or(0, |before| before.saturating_add(1));
            if let Some(range) = self.services.get_mut(position..=i) {
                range.rotate_right(1);
            }
        }
    }

    fn load_enabled(&mut self, directory: &[u8]) -> Result<(), ()> {
        let mut dir = match ReadDir::open(directory) {
            Ok(dir) => dir,
            Err(Errno::ENOENT) => return Ok(()),
            Err(error) => {
                error!(self.log, directory, ": cannot open: errno ", error.raw());
                return Err(());
            }
        };
        while let Ok(Some(entry)) = dir.next_entry() {
            let Some(name) = unit_stem(entry.name) else { continue };
            if name.len() >= NAME_MAX {
                error!(self.log, entry.name, ": invalid enabled unit name");
                continue;
            }
            let Some(index) = self.find(name) else {
                error!(self.log, name, ": enabled unit has no available definition");
                continue;
            };
            let mut path = Text::<PATH_MAX>::new();
            put!(path, directory, "/", entry.name);
            if path.truncated() {
                error!(self.log, name, ": enabled path too long");
                continue;
            }
            if !matches!(fs::lstat(path.as_bytes()), Ok(st) if st.is_symlink()) {
                error!(self.log, path, ": enabled entry is not a symlink");
                continue;
            }
            let mut target = [0u8; PATH_MAX - 1];
            let target = match fs::readlink(path.as_bytes(), &mut target) {
                // A link that fills the buffer may have been cut short.
                Ok(len) if len < target.len() => target.get(..len).unwrap_or(&[]),
                _ => {
                    error!(self.log, path, ": cannot read the enabled symlink");
                    continue;
                }
            };
            let mut expected = Text::<PATH_MAX>::new();
            put!(expected, "../available/", name, ".conf");
            if target == expected.as_bytes() {
                if let Some(svc) = self.services.get_mut(index) {
                    svc.enabled = true;
                }
            } else {
                error!(self.log, path, ": symlink must point at ../available/", name, ".conf");
            }
        }
        Ok(())
    }

    /// Computes a start order in which every unit comes after the units its `after`
    /// and `requires` keys name. Units in a dependency cycle are marked and left out;
    /// a unit that names an unknown unit is marked as a configuration error. Returns
    /// how many entries of `order` were filled with unit indexes.
    pub fn order(&mut self, order: &mut [usize; MAX_SERVICES]) -> usize {
        let mut indegree = [0u32; MAX_SERVICES];
        let mut used = [false; MAX_SERVICES];
        let mut ordered = 0usize;
        let count = self.count.min(MAX_SERVICES);
        let ServiceTable { services, log, .. } = self;
        let Some(services) = services.get_mut(..count) else { return 0 };

        for i in 0..count {
            let mut known = 0u32;
            let mut unknown = false;
            if let Some(svc) = services.get(i) {
                for (key, deps) in [("after", &svc.after), ("requires", &svc.requires)] {
                    for dep in deps.iter() {
                        if services.iter().any(|other| other.name.as_bytes() == dep) {
                            known = known.saturating_add(1);
                        } else {
                            error!(log, svc.name, ": ", key, " refers to unknown service '", dep, "'");
                            unknown = true;
                        }
                    }
                }
            }
            if let (Some(svc), Some(degree)) = (services.get_mut(i), indegree.get_mut(i)) {
                svc.cycle = false;
                svc.config_error |= unknown;
                *degree = known;
            }
        }

        // Repeatedly take the first unit that waits for nothing, and release the
        // units that were waiting for it.
        while let Some(pick) =
            (0..count).find(|&i| used.get(i) == Some(&false) && indegree.get(i) == Some(&0))
        {
            if let Some(flag) = used.get_mut(pick) {
                *flag = true;
            }
            if let Some(slot) = order.get_mut(ordered) {
                *slot = pick;
            }
            ordered = ordered.saturating_add(1);
            let Some(picked) = services.get(pick).map(|svc| svc.name) else { break };
            for (i, svc) in services.iter().enumerate() {
                if used.get(i) != Some(&false) {
                    continue;
                }
                // A unit may name the same unit under both keys; each mention counted.
                let mentions =
                    svc.after.iter().chain(svc.requires.iter()).filter(|dep| *dep == picked.as_bytes());
                if let Some(degree) = indegree.get_mut(i) {
                    *degree = degree.saturating_sub(mentions.count() as u32);
                }
            }
        }

        if ordered < count {
            for (svc, _) in services.iter_mut().zip(used).filter(|(_, used)| !used) {
                svc.cycle = true;
                svc.config_error = true;
                error!(log, svc.name, ": dependency cycle");
            }
        }
        ordered
    }
}

/// The unit name in a directory entry `NAME.conf`; `None` for hidden files and other
/// names.
fn unit_stem(file_name: &[u8]) -> Option<&[u8]> {
    if file_name.first() == Some(&b'.') {
        return None;
    }
    file_name.strip_suffix(b".conf").filter(|stem| !stem.is_empty())
}

fn parse_seconds(value: &[u8]) -> Option<u32> {
    util::parse_uint(value).filter(|&seconds| seconds <= 3600).map(|seconds| seconds.saturating_mul(1000))
}

/// Which keys a unit file has set so far; most may appear only once.
#[derive(Default)]
struct Seen {
    exec: bool,
    kind: bool,
    restart: bool,
    restart_delay: bool,
    stop_timeout: bool,
    start_timeout: bool,
    workdir: bool,
    console: bool,
}

/// Reads the unit file `path` into `svc`. On failure the error is in `log` and the
/// unit keeps whatever was set before the faulty line.
fn parse_unit(svc: &mut Service, path: &[u8], log: &mut ErrorLog) -> Result<(), ()> {
    let mut buffer = [0u8; UNIT_CAP];
    let length = match util::read_file(path, &mut buffer) {
        Ok(length) => length,
        Err(error) => {
            error!(log, path, ": cannot read: errno ", error.raw());
            return Err(());
        }
    };
    let mut seen = Seen::default();
    let mut line_number = 0u32;

    for raw_line in until_nul(buffer.get(..length).unwrap_or(&[])).split(|&byte| byte == b'\n') {
        line_number = line_number.saturating_add(1);
        let line = trim(raw_line);
        if line.is_empty() || line.first() == Some(&b'#') {
            continue;
        }
        if let Err(problem) = parse_line(svc, line, &mut seen) {
            match problem {
                Problem::Text(text) => error!(log, path, ":", line_number, ": ", text),
                Problem::UnknownKey(key) => {
                    error!(log, path, ":", line_number, ": unknown key '", key, "'")
                }
            }
            return Err(());
        }
    }

    if !seen.exec {
        error!(log, path, ": exec is required");
        return Err(());
    }
    if svc.kind == ServiceType::Oneshot && svc.console == Console::Interactive {
        // Boot waits for a oneshot; an interactive one would hold PID 1 there.
        error!(log, path, ": console = interactive is only valid for simple services");
        return Err(());
    }
    if svc.kind == ServiceType::Oneshot {
        if seen.restart && svc.restart != RestartPolicy::No {
            error!(log, path, ": oneshot services cannot use restart other than no");
            return Err(());
        }
        svc.restart = RestartPolicy::No;
        if !seen.start_timeout {
            svc.start_timeout_ms = 30000;
        }
    } else if seen.start_timeout {
        error!(log, path, ": start_timeout is only valid for oneshot services");
        return Err(());
    }
    Ok(())
}

/// Why a line of a unit file was rejected.
enum Problem<'a> {
    Text(&'static str),
    UnknownKey(&'a [u8]),
}

/// Applies one `key = value` line (already trimmed, not empty, not a comment).
fn parse_line<'a>(svc: &mut Service, line: &'a [u8], seen: &mut Seen) -> Result<(), Problem<'a>> {
    let Some(equals) = line.iter().position(|&byte| byte == b'=') else {
        return Err(Problem::Text("expected key = value"));
    };
    let key = trim(line.get(..equals).unwrap_or(&[]));
    let value = trim(line.get(equals.saturating_add(1)..).unwrap_or(&[]));
    // True if the key was already seen; marks it as seen either way.
    let repeated = |flag: &mut bool| core::mem::replace(flag, true);

    match key {
        b"description" => svc.description.set(value),
        b"exec" => {
            if repeated(&mut seen.exec) {
                return Err(Problem::Text("duplicate exec"));
            }
            if value.first() != Some(&b'/') || value.len() >= PATH_MAX {
                return Err(Problem::Text("exec must be an absolute path"));
            }
            svc.exec.set(value);
        }
        b"arg" => {
            let Some(slot) = svc.args.get_mut(svc.arg_count) else {
                return Err(Problem::Text("too many args"));
            };
            if value.len() >= PATH_MAX {
                return Err(Problem::Text("arg too long"));
            }
            slot.set(value);
            svc.arg_count = svc.arg_count.saturating_add(1);
        }
        b"type" => {
            if repeated(&mut seen.kind) {
                return Err(Problem::Text("duplicate type"));
            }
            svc.kind = match value {
                b"simple" => ServiceType::Simple,
                b"oneshot" => ServiceType::Oneshot,
                _ => return Err(Problem::Text("type must be simple or oneshot")),
            };
        }
        b"restart" => {
            if repeated(&mut seen.restart) {
                return Err(Problem::Text("duplicate restart"));
            }
            svc.restart = match value {
                b"no" => RestartPolicy::No,
                b"on-failure" => RestartPolicy::OnFailure,
                b"always" => RestartPolicy::Always,
                _ => return Err(Problem::Text("restart must be no, on-failure or always")),
            };
        }
        b"restart_delay" => match (repeated(&mut seen.restart_delay), parse_seconds(value)) {
            (false, Some(ms)) => svc.restart_delay_ms = ms,
            _ => return Err(Problem::Text("invalid restart_delay")),
        },
        b"stop_timeout" => match (repeated(&mut seen.stop_timeout), parse_seconds(value)) {
            (false, Some(ms)) => svc.stop_timeout_ms = ms,
            _ => return Err(Problem::Text("invalid stop_timeout")),
        },
        b"start_timeout" => match (repeated(&mut seen.start_timeout), parse_seconds(value)) {
            (false, Some(ms)) => svc.start_timeout_ms = ms,
            _ => return Err(Problem::Text("invalid start_timeout")),
        },
        b"workdir" => {
            if repeated(&mut seen.workdir) || value.first() != Some(&b'/') || value.len() >= PATH_MAX {
                return Err(Problem::Text("workdir must be an absolute path"));
            }
            svc.workdir.set(value);
        }
        b"console" => {
            if repeated(&mut seen.console) {
                return Err(Problem::Text("duplicate console"));
            }
            svc.console = match value {
                b"interactive" => Console::Interactive,
                b"yes" | b"true" | b"1" => Console::Yes,
                b"no" | b"false" | b"0" => Console::No,
                _ => return Err(Problem::Text("console must be yes, no or interactive")),
            };
        }
        b"after" => {
            if svc.after.parse(value).is_err() {
                return Err(Problem::Text("invalid after list"));
            }
        }
        b"requires" => {
            if svc.requires.parse(value).is_err() {
                return Err(Problem::Text("invalid requires list"));
            }
        }
        _ => return Err(Problem::UnknownKey(key)),
    }
    Ok(())
}
