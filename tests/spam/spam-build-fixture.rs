//! Test-only `spam` for the host suite of `spam build` (Stage 8 #11 part 3,
//! D-133): the real command with the fault checkpoints of `spam-fault` and a
//! stand-in for the build sandbox. The stand-in never executes the build script
//! or anything else: it records the job it was given in the build log and, for
//! each unpacked source `src/NAME`, follows the plain instructions in
//! `src/NAME/fake-install` (one per line):
//!
//! - `dir PATH MODE`, `file PATH MODE TEXT...`, `symlink TARGET PATH`: create in
//!   `$DESTDIR` (MODE octal);
//! - `copy FROM PATH MODE`: copy `src/NAME/FROM` to `$DESTDIR/PATH`;
//! - `depcopy DEP FROM PATH MODE`: copy `FROM` of build dependency DEP's tree
//!   (what the script sees at `/deps/DEP/FROM`) to `$DESTDIR/PATH`, opening every
//!   component without following symbolic links;
//! - `env PATH`: write the job's environment to `$DESTDIR/PATH`, one per line;
//! - `log TEXT...`: write TEXT to the log (`\e` stands for the ESC byte);
//! - `exit N`, `signal N`, `timeout`: end the "run" that way.
//!
//! The real sandbox is exercised only in QEMU (`run-test-spam-build`).
#![no_std]
#![no_main]
extern crate alloc;
#[path = "fault-checkpoint.rs"]
mod fault_checkpoint;
use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;
use fault_checkpoint::checkpoint;
use sloplibc::ffi;
use spam::build::Job;
use spam::fs::{cstr, Fd};
use spam::sandbox::{Error, Outcome};

sloplibc::entry!(fixture_main);
fn fixture_main(args: sloplibc::args::Args) -> i32 {
    spam::cli::run_with(args, checkpoint, stand_in)
}

fn open_abs(path: &str) -> Option<Fd> {
    let p = cstr(path).ok()?;
    // SAFETY: p is terminated; a directory opened without following a final link.
    let fd = unsafe { ffi::openat(ffi::AT_FDCWD, p.as_ptr(), ffi::O_DIRECTORY | ffi::O_NOFOLLOW | ffi::O_CLOEXEC) };
    (fd >= 0).then_some(Fd(fd))
}

fn log(fd: i32, text: &str) {
    let _ = sloplibc::io::write_all(fd, text.as_bytes());
}

fn create(dir: &Fd, path: &str, bytes: &[u8], mode: u32) -> bool {
    dir.write_new_mode(path, bytes, mode).is_ok()
}

fn stand_in(job: &Job) -> Result<Outcome, Error> {
    let fail = |why: &'static str| Err(Error::Unverifiable(why));
    log(job.log, &format!("stand-in: script={} seconds={}\n", job.script, job.seconds));
    for e in job.env {
        log(job.log, &format!("stand-in: env {}\n", e));
    }
    for d in job.dependencies {
        log(job.log, &format!("stand-in: dependency {} at {}\n", d.name, d.host));
    }
    let Some(recipe) = open_abs(job.recipe) else { return fail("recipe input") };
    let names = recipe.children(".").unwrap_or_default();
    log(job.log, &format!("stand-in: recipe input holds {}\n", names.join(" ")));
    let Some(area) = open_abs(job.area) else { return fail("build area") };
    // Opened per instruction, so a test may replace destdir before the run.
    let destdir = || area.dir("destdir").ok();
    let Ok(src) = area.dir("src") else { return fail("src") };
    let trees = src.children(".").unwrap_or_default();
    log(job.log, &format!("stand-in: src holds {}\n", trees.join(" ")));
    for tree in trees {
        let Ok(t) = src.dir(&tree) else { continue };
        let Ok(text) = t.read("fake-install", 1 << 20, false) else { continue };
        let text = String::from_utf8(text).unwrap_or_default();
        for line in text.lines() {
            let w: Vec<&str> = line.split(' ').collect();
            let mode = |s: &str| u32::from_str_radix(s, 8).unwrap_or(0o644);
            let ok = match w.as_slice() {
                ["dir", path, m] => destdir().is_some_and(|d| d.mkdir_mode(path, mode(m)).is_ok()),
                ["file", path, m, rest @ ..] => destdir().is_some_and(|d| create(&d, path, format!("{}\n", rest.join(" ")).as_bytes(), mode(m))),
                ["symlink", target, path] => destdir().is_some_and(|d| d.link(path, target).is_ok()),
                ["copy", from, path, m] => match t.read(from, 1 << 24, false) {
                    Ok(bytes) => destdir().is_some_and(|d| create(&d, path, &bytes, mode(m))),
                    Err(_) => false,
                },
                ["depcopy", dep, from, path, m] => match dependency_file(job, dep, from) {
                    Some(bytes) => destdir().is_some_and(|d| create(&d, path, &bytes, mode(m))),
                    None => false,
                },
                ["env", path] => {
                    let mut all = job.env.join("\n");
                    all.push('\n');
                    destdir().is_some_and(|d| create(&d, path, all.as_bytes(), 0o644))
                }
                ["log", rest @ ..] => {
                    log(job.log, &format!("{}\n", rest.join(" ").replace("\\e", "\u{1b}")));
                    true
                }
                ["exit", n] => return Ok(Outcome::Exited(n.parse().unwrap_or(1))),
                ["signal", n] => return Ok(Outcome::Signaled(n.parse().unwrap_or(9))),
                ["timeout"] => return Ok(Outcome::TimedOut),
                [""] => true,
                _ => false,
            };
            if !ok {
                log(job.log, &format!("stand-in: failed: {}\n", line));
                return Ok(Outcome::Exited(70));
            }
        }
    }
    Ok(Outcome::Exited(0))
}

/// A file of a build dependency's tree, every component opened without following
/// symbolic links (the stand-in reads what a script could, never more).
fn dependency_file(job: &Job, dep: &str, from: &str) -> Option<Vec<u8>> {
    let shown = job.dependencies.iter().find(|d| d.name == dep)?;
    let mut dir = open_abs(&shown.host)?;
    let mut parts: Vec<&str> = from.split('/').collect();
    let leaf = parts.pop()?;
    for p in parts {
        dir = dir.dir(p).ok()?;
    }
    dir.read(leaf, 1 << 24, false).ok()
}
