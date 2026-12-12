//! Test-only signed package builder; its fixed seed must never be trusted in use.
#![no_std]
#![no_main]
extern crate alloc;
use alloc::{format, string::ToString, vec::Vec};
use sloplibc::{ffi, io::write_all};
use spam::{
    database,
    package::{self, Content, Entry},
};
const SEED: [u8; 32] = [77; 32];
sloplibc::entry!(fixture_main);
fn fixture_main(args: sloplibc::args::Args) -> i32 {
    let raw: Vec<_> = args.skip(1).collect();
    if raw.len() == 1 && raw[0] == b"key" {
        return i32::from(write_all(1, &package::public_key(&SEED)).is_err());
    }
    if raw.len() < 4 || raw.len() > 12 || raw[0] != b"build" {
        return 2;
    }
    let values: Vec<_> = raw.iter().map(|b| core::str::from_utf8(b)).collect();
    let Ok(values) = values.into_iter().collect::<Result<Vec<_>, _>>() else {
        return 2;
    };
    let (name, version, path) = (values[1], values[2], values[3]);
    // Stage 8 #12 part 6 (D-137): the path `-` builds a metapackage, a package
    // with no files (stdin is not read).
    let meta = path == "-";
    if !database::identifier(name)
        || spam::version::Version::parse(version).is_err()
        || !(meta || package::valid_path(path))
    {
        return 2;
    }
    let target = values.get(4).copied().unwrap_or("");
    let dependency = values.get(5).copied().unwrap_or("");
    let architecture = values.get(6).copied().unwrap_or("x86_64");
    let mode = match u32::from_str_radix(values.get(7).copied().unwrap_or("755"), 8) {
        Ok(v) => v,
        Err(_) => return 2,
    };
    if !database::identifier(architecture) {
        return 2;
    }
    let mut entries = Vec::new();
    let mut offset = 0;
    let components = if meta { 0 } else { path.split('/').count() - 1 };
    for component in path.split('/').take(components) {
        offset += component.len();
        entries.push(Entry {
            path: path[..offset].to_string(),
            mode: 0o755,
            content: Content::Directory,
        });
        offset += 1;
    }
    let data = if meta {
        Vec::new()
    } else {
        match read_input() {
            Some(data) => data,
            None => return 1,
        }
    };
    if !meta {
        entries.push(Entry {
            path: path.to_string(),
            mode: if target.is_empty() { mode } else { 0o777 },
            content: if target.is_empty() {
                Content::File(data)
            } else {
                Content::Symlink(target.to_string())
            },
        });
    }
    let array = |text: &str| {
        spam::json::to_string(&spam::json::Json::Array(
            text.split(';')
                .filter(|s| !s.is_empty())
                .map(|s| spam::json::Json::String(s.to_string()))
                .collect(),
        ))
    };
    let dependencies = array(dependency);
    let optional = array(values.get(8).copied().unwrap_or(""));
    let provides = array(values.get(9).copied().unwrap_or(""));
    let conflicts = array(values.get(10).copied().unwrap_or(""));
    // Stage 8 #9 part 2: an optional description (for `spam search` tests).
    let description = values.get(11).copied().unwrap_or("Core test");
    if description.is_empty() || description.contains('\'') || description.chars().any(char::is_control) {
        return 2;
    }
    let metadata=format!("[package]\nname='{}'\nversion='{}'\narchitecture=['{}']\ndescription='{}'\nlicense='MIT'\nmaintainer='Slopinux tests'\nprovides={}\nconflicts={}\n[dependencies]\nruntime={}\nbuild=[]\noptional={}\n",name,version,architecture,description,provides,conflicts,dependencies,optional);
    match package::build(&metadata, &entries, &SEED) {
        Ok(bytes) => i32::from(write_all(1, &bytes).is_err()),
        Err(_) => 1,
    }
}

/// Standard input, at most 1 MiB; None on a read error or a larger input.
fn read_input() -> Option<Vec<u8>> {
    let mut data = Vec::new();
    let mut buf = [0u8; 4096];
    loop {
        // SAFETY: writable buffer, exact bound.
        let n = unsafe { ffi::read(0, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            return None;
        }
        if n == 0 {
            return Some(data);
        }
        if data.len() + n as usize > 1024 * 1024 {
            return None;
        }
        data.extend_from_slice(&buf[..n as usize]);
    }
}
