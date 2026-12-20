//! Test-only repository writer (Stage 8 #9 part 2, D-114): writes a signed
//! repository directory described by a JSON document on stdin, signing with the
//! fixed test seeds of repo-fixture.rs, which must never be trusted in use.
//! Publisher commands (`spam repo create|publish|sign`) are a later work item;
//! tests create repositories with this program, from the library's `repo_sign`.
//!
//! `spam-repo-fixture keys` prints the public keys of seeds 0..16, one hex line each.
//! `spam-repo-fixture write < SPEC` writes the files and prints
//! `{"roots":{"N":"<SHA-256 of metadata/root/N.json>",…}}`. SPEC:
//! `{"dir":ABS,"name":N,"roots":[ROOT…],"release":RELEASE|null}` with
//! ROOT `{"version":V,"issued":T,"expires":T,"signers":[i…],"roles":{"root":
//! {"keys":[i…],"threshold":M},"timestamp":…,"snapshot":…,"targets":…}}` and
//! RELEASE `{"timestamp":V,"snapshot":V,"targets":V,"issued":T,"expires":[T,T,T],
//! "signers":[[i…],[i…],[i…]],"packages":[{"file":ABS,"url":PATH,"keys":[HEX…],
//! "listed":[HEX…],"override":{FIELD:VALUE…},"copy":BOOL}…],"synthetic":{"count":N,"prefix":P},
//! "recipes":[NAME…],"roles":["timestamp","snapshot","targets"]}` (`roles`: the
//! files to write; default all three).
#![no_std]
#![no_main]
extern crate alloc;
#[path = "repo-fixture.rs"]
mod repo_fixture;
use alloc::{
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::{ffi, outln};
use spam::{
    fs::{self, Fd},
    json::{self, Json},
    package,
    repo_metadata::{hex, unhex, Document, Header, Key, MetaRef, RoleKeys, Root, Snapshot, Target, Targets, Timestamp},
    repo_sign, repository,
};

sloplibc::entry!(fixture_main);

fn fixture_main(args: sloplibc::args::Args) -> i32 {
    let raw: Vec<_> = args.skip(1).collect();
    match raw.as_slice() {
        [b"keys"] => {
            for i in 0..16 {
                if outln!("{}", hex(&repo_sign::public_key(&repo_fixture::seed(i)))).is_err() {
                    return 1;
                }
            }
            0
        }
        [b"write"] => match write() {
            Ok(text) => i32::from(outln!("{}", text).is_err()),
            Err(message) => {
                let _ = sloplibc::errln!("spam-repo-fixture: {}", message);
                1
            }
        },
        _ => 2,
    }
}

fn stdin() -> Result<Vec<u8>, String> {
    let mut data = Vec::new();
    let mut buf = [0u8; 4096];
    loop {
        // SAFETY: writable buffer of exactly its length.
        let n = unsafe { ffi::read(0, buf.as_mut_ptr().cast(), buf.len()) };
        if n < 0 {
            if ffi::errno() == ffi::EINTR {
                continue;
            }
            return Err("read stdin".to_string());
        }
        if n == 0 {
            return Ok(data);
        }
        data.extend_from_slice(&buf[..n as usize]);
        if data.len() > 1 << 20 {
            return Err("spec too large".to_string());
        }
    }
}

fn num(v: &Json, key: &str) -> Result<u64, String> {
    v.get(key).and_then(Json::as_u64).ok_or_else(|| format!("missing number {}", key))
}

fn indexes(v: Option<&Json>) -> Result<Vec<usize>, String> {
    v.and_then(Json::as_array)
        .ok_or("missing index list")?
        .iter()
        .map(|i| i.as_u64().filter(|&n| n < 16).map(|n| n as usize).ok_or_else(|| "bad seed index".to_string()))
        .collect()
}

fn header(name: &str, version: u64, issued: u64, expires: u64) -> Header {
    Header {
        repository: name.to_string(),
        version,
        issued,
        expires,
    }
}

fn role(v: &Json, which: &str) -> Result<RoleKeys, String> {
    let r = v.get(which).ok_or_else(|| format!("missing role {}", which))?;
    Ok(RoleKeys {
        keys: indexes(r.get("keys"))?
            .into_iter()
            .map(|i| repo_sign::public_key(&repo_fixture::seed(i)))
            .collect(),
        threshold: num(r, "threshold")?,
    })
}

fn sign<T: Document + PartialEq>(doc: &T, signers: &[usize]) -> Result<Vec<u8>, String> {
    let seeds: Vec<[u8; 32]> = signers.iter().map(|&i| repo_fixture::seed(i)).collect();
    repo_sign::sign(doc, &seeds).map_err(|e| format!("sign: {:?}", e))
}

/// Write `bytes` at `path` below `dir`, creating parent directories (0755).
fn put(dir: &Fd, path: &str, bytes: &[u8]) -> Result<(), String> {
    let mut parts: Vec<&str> = path.split('/').collect();
    let leaf = parts.pop().ok_or("empty path")?;
    let mut held: Option<Fd> = None;
    for part in parts {
        let parent = held.as_ref().unwrap_or(dir);
        let next = match parent.dir(part) {
            Ok(fd) => fd,
            Err(_) => parent.mkdir_mode(part, 0o755).map_err(|e| format!("mkdir {}: {:?}", part, e))?,
        };
        held = Some(next);
    }
    let parent = held.as_ref().unwrap_or(dir);
    let _ = parent.unlink(leaf);
    parent
        .write_new_mode(leaf, bytes, 0o644)
        .map_err(|e| format!("write {}: {:?}", path, e))
}

fn write() -> Result<String, String> {
    let spec = json::parse(&stdin()?).map_err(|_| "spec is not JSON")?;
    let dir_path = spec.get("dir").and_then(Json::as_str).ok_or("missing dir")?;
    let name = spec.get("name").and_then(Json::as_str).ok_or("missing name")?;
    let dir = fs::absolute(dir_path, true).map_err(|e| format!("open {}: {:?}", dir_path, e))?;
    let mut roots = Vec::new();
    for r in spec.get("roots").and_then(Json::as_array).ok_or("missing roots")? {
        let roles = r.get("roles").ok_or("missing roles")?;
        let doc = Root {
            header: header(name, num(r, "version")?, num(r, "issued")?, num(r, "expires")?),
            root: role(roles, "root")?,
            timestamp: role(roles, "timestamp")?,
            snapshot: role(roles, "snapshot")?,
            targets: role(roles, "targets")?,
        };
        let bytes = sign(&doc, &indexes(r.get("signers"))?)?;
        put(&dir, &repository::root_path(doc.header.version), &bytes)?;
        roots.push((
            format!("{}", doc.header.version),
            Json::String(hex(&package::sha256(&bytes))),
        ));
    }
    if let Some(release) = spec.get("release").filter(|r| !matches!(r, Json::Null)) {
        let issued = num(release, "issued")?;
        let expires: Vec<u64> = release
            .get("expires")
            .and_then(Json::as_array)
            .ok_or("missing expires")?
            .iter()
            .map(|e| e.as_u64().ok_or_else(|| "bad expiry".to_string()))
            .collect::<Result<_, _>>()?;
        let signers: Vec<Vec<usize>> = release
            .get("signers")
            .and_then(Json::as_array)
            .ok_or("missing signers")?
            .iter()
            .map(|s| indexes(Some(s)))
            .collect::<Result<_, _>>()?;
        if expires.len() != 3 || signers.len() != 3 {
            return Err("expires and signers need three entries".to_string());
        }
        let mut packages: Vec<Target> = Vec::new();
        for p in release.get("packages").and_then(Json::as_array).ok_or("missing packages")? {
            let file = p.get("file").and_then(Json::as_str).ok_or("missing file")?;
            let url = p.get("url").and_then(Json::as_str).ok_or("missing url")?;
            let keys: Vec<Key> = p
                .get("keys")
                .and_then(Json::as_array)
                .ok_or("missing keys")?
                .iter()
                .map(|k| k.as_str().and_then(unhex::<32>).ok_or_else(|| "bad key".to_string()))
                .collect::<Result<_, _>>()?;
            let bytes = fs::read_external(file, package::MAX_PACKAGE, false).map_err(|e| format!("read {}: {:?}", file, e))?;
            let mut entry = repository::describe(&bytes, url, &keys).map_err(|e| format!("describe {}: {:?}", file, e))?;
            // `listed`: publisher keys the entry names instead (tests of an
            // archive signed by a key the metadata does not name).
            if let Some(listed) = p.get("listed").and_then(Json::as_array) {
                entry.keys = listed
                    .iter()
                    .map(|k| k.as_str().and_then(unhex::<32>).ok_or_else(|| "bad listed key".to_string()))
                    .collect::<Result<_, _>>()?;
            }
            // `override`: entry fields that differ from the archive's own
            // metadata (tests of the comparison in `check_package`).
            if let Some(Json::Object(fields)) = p.get("override") {
                for (field, value) in fields {
                    let list = || -> Result<Vec<String>, String> {
                        value
                            .as_array()
                            .ok_or("override list")?
                            .iter()
                            .map(|v| v.as_str().map(ToString::to_string).ok_or_else(|| "override item".to_string()))
                            .collect()
                    };
                    let text = || value.as_str().map(ToString::to_string).ok_or_else(|| "override text".to_string());
                    match field.as_str() {
                        "name" => entry.name = text()?,
                        "version" => entry.version = text()?,
                        "description" => entry.description = text()?,
                        "architecture" => entry.architecture = list()?,
                        "runtime" => entry.runtime = list()?,
                        "build" => entry.build = list()?,
                        "optional" => entry.optional = list()?,
                        "provides" => entry.provides = list()?,
                        "conflicts" => entry.conflicts = list()?,
                        // A signed length other than the archive's (D-118: the
                        // 128 MiB bound checked before any download).
                        "length" => entry.length = value.as_u64().ok_or("override length")?,
                        _ => return Err(format!("unknown override {}", field)),
                    }
                }
            }
            packages.push(entry);
            if !url.starts_with("http://") && !url.starts_with("https://") && p.get("copy").and_then(Json::as_bool) != Some(false) {
                put(&dir, url, &bytes)?;
            }
        }
        // `synthetic`: COUNT entries `PREFIXi` 1.0.0 without archives (load-cost
        // measurements only; they can never be installed).
        if let Some(synthetic) = release.get("synthetic") {
            let count = num(synthetic, "count")?;
            let prefix = synthetic.get("prefix").and_then(Json::as_str).ok_or("synthetic prefix")?;
            for i in 0..count {
                packages.push(Target {
                    name: format!("{}{}", prefix, i),
                    version: "1.0.0".to_string(),
                    description: format!("Synthetic package {} for measuring metadata load times", i),
                    architecture: alloc::vec!["x86_64".to_string()],
                    url: format!("packages/{}{}.slpkg", prefix, i),
                    length: 4096,
                    sha256: package::sha256(format!("{}{}", prefix, i).as_bytes()),
                    keys: alloc::vec![[7u8; 32]],
                    runtime: alloc::vec![format!("{}{}@>=1.0.0", prefix, (i + 1) % count.max(1))],
                    build: Vec::new(),
                    optional: Vec::new(),
                    provides: Vec::new(),
                    conflicts: Vec::new(),
                });
            }
        }
        // Entries of a kind this version does not read (build recipes, #11).
        let mut recipes: Vec<String> = Vec::new();
        if let Some(list) = release.get("recipes").and_then(Json::as_array) {
            for r in list {
                if r.as_object().is_some() {
                    recipes.push(json::to_string(r));
                    continue;
                }
                let n = r.as_str().ok_or("bad recipe name")?;
                recipes.push(format!("{{\"kind\":\"recipe\",\"name\":\"{}\"}}", n));
            }
        }
        let doc = Targets {
            header: header(name, num(release, "targets")?, issued, expires[2]),
            packages,
            recipes: Vec::new(),
            unread: Vec::new(),
            removed: Vec::new(),
        };
        let doc = if recipes.is_empty() {
            doc
        } else {
            let mut text = doc.document().map_err(|e| format!("targets: {:?}", e))?;
            let marker = "\"packages\":[";
            let at = text.find(marker).ok_or("targets text")? + marker.len();
            let mut insert = recipes.join(",");
            if !text[at..].starts_with(']') {
                insert.push(',');
            }
            text.insert_str(at, &insert);
            Targets::parse(&text).map_err(|e| format!("recipe targets: {:?}", e))?
        };
        let all = ["timestamp", "snapshot", "targets"];
        let wanted: Vec<String> = match release.get("roles").and_then(Json::as_array) {
            Some(list) => list.iter().filter_map(|r| r.as_str().map(ToString::to_string)).collect(),
            None => all.iter().map(|s| s.to_string()).collect(),
        };
        let targets = sign(&doc, &signers[2])?;
        let snapshot = sign(
            &Snapshot {
                header: header(name, num(release, "snapshot")?, issued, expires[1]),
                targets: MetaRef::describe(num(release, "targets")?, &targets),
            },
            &signers[1],
        )?;
        let timestamp = sign(
            &Timestamp {
                header: header(name, num(release, "timestamp")?, issued, expires[0]),
                snapshot: MetaRef::describe(num(release, "snapshot")?, &snapshot),
            },
            &signers[0],
        )?;
        if wanted.iter().any(|w| w == "targets") {
            put(&dir, &repository::targets_path(num(release, "targets")?), &targets)?;
        }
        if wanted.iter().any(|w| w == "snapshot") {
            put(&dir, &repository::snapshot_path(num(release, "snapshot")?), &snapshot)?;
        }
        if wanted.iter().any(|w| w == "timestamp") {
            put(&dir, repository::TIMESTAMP_PATH, &timestamp)?;
        }
    }
    Ok(json::to_string(&Json::Object(
        [("roots".to_string(), Json::Object(roots.into_iter().collect()))]
            .into_iter()
            .collect(),
    )))
}
