//! Stage 8 #11 part 2 (D-129): generated inputs for the tar reader, the pax record
//! parser and the unified-diff parser and applier (criterion 3). Half the inputs
//! come from generators, half are mutations; tar mutations also edit header bytes
//! and then fix the checksum, so they reach the checks behind it.
//!
//! Tar: parsing is deterministic; an accepted archive has only canonical relative
//! paths, modes within 0o777, sorted unique entries, every parent a directory
//! entry, links that the reference resolver of link-fuzz.rs resolves inside the
//! tree, file data inside the input,
//! at most `MAX_ENTRIES` entries and `MAX_UNPACKED` bytes; an archive generated
//! valid by construction and not mutated parses to exactly the generated entries;
//! the gzip layer returns the same bytes.
//! pax: records are deterministic and write back to the same records.
//! Patches: a diff written by the test's own diff writer (an LCS edit script with
//! 0 to 3 context lines, `\ No newline` markers, creations and deletions) parses
//! and applies to exactly the new text; mutated patches never panic.
use super::link_fuzz::{reference, Node};
use super::tar_fixture::{self as t, h, H, BLOCK, FILE};
use super::{hex, mutate, Rng};
use alloc::collections::{BTreeMap, BTreeSet};
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec::Vec;
use spam::package::{valid_path, MAX_ENTRIES, MAX_UNPACKED};
use spam::patch::{self, Line};
use spam::patch_apply::apply_file;
use spam::tar::{self, Archive, Content};
use spam::tar_pax;

#[derive(Debug, Clone, PartialEq, Eq)]
enum Kind {
    File(Vec<u8>),
    Dir,
    Link(String),
}

/// A generated archive, the offsets of its header blocks and, when it was built
/// valid, the entries it must parse to (sorted by path).
struct Generated {
    bytes: Vec<u8>,
    headers: Vec<usize>,
    expected: Option<Vec<(String, u32, Kind)>>,
}

const NAMES: &[&str] = &["a", "b", "src", "x.c", "\u{e9}t\u{e9}", "Makefile", "README", "z"];

fn header_at(out: &mut Vec<u8>, headers: &mut Vec<usize>, build: impl FnOnce(&mut Vec<u8>)) {
    let start = out.len();
    build(out);
    // Every block this call wrote that starts a header (meta headers included).
    let mut pos = start;
    while pos < out.len() {
        headers.push(pos);
        let size = tar::octal(&out[pos + 124..pos + 136]).unwrap_or(0) as usize;
        pos += BLOCK + size.div_ceil(BLOCK) * BLOCK;
    }
}

/// Write `name` the way a real tool might: plain, ustar prefix, GNU long name or pax.
fn named(rng: &mut Rng, out: &mut Vec<u8>, headers: &mut Vec<usize>, name: &str, mut hd: H, data: &[u8]) {
    let bytes = name.as_bytes();
    let style = rng.below(4);
    if bytes.len() <= 100 && style < 2 {
        header_at(out, headers, |o| t::entry(o, &H { name: bytes, ..hd }, data));
    } else if style == 2 && bytes.len() <= 255 && name.contains('/') {
        let cut = name.rfind('/').unwrap_or(0);
        let (prefix, rest) = (&bytes[..cut], &bytes[cut + 1..]);
        if prefix.len() <= 155 && rest.len() <= 100 && !rest.is_empty() {
            hd.gnu = false;
            header_at(out, headers, |o| t::entry(o, &H { name: rest, prefix, ..hd }, data));
        } else {
            header_at(out, headers, |o| t::pax(o, b'x', &[(b"path", bytes)]));
            header_at(out, headers, |o| t::entry(o, &H { name: b"pax", ..hd }, data));
        }
    } else if style == 3 {
        let mut long = bytes.to_vec();
        long.push(0);
        header_at(out, headers, |o| t::long(o, b'L', &long));
        header_at(out, headers, |o| t::entry(o, &H { name: b"././@LongLink", gnu: true, ..hd }, data));
    } else {
        header_at(out, headers, |o| t::pax(o, b'x', &[(b"path", bytes), (b"mtime", b"1700000000.5")]));
        header_at(out, headers, |o| t::entry(o, &H { name: b"pax", ..hd }, data));
    }
}

fn gen_valid(rng: &mut Rng) -> Generated {
    let mut out = Vec::new();
    let mut headers = Vec::new();
    let mut expected: Vec<(String, u32, Kind)> = Vec::new();
    let mut dirs: Vec<String> = Vec::new();
    let mut files: Vec<(String, u32, Vec<u8>)> = Vec::new();
    let mut paths = BTreeSet::new();
    if rng.chance(20) {
        header_at(&mut out, &mut headers, |o| t::pax(o, b'g', &[(b"comment", b"0123abcd")]));
    }
    for _ in 0..rng.below(10) {
        let parent = if dirs.is_empty() || rng.chance(30) { String::new() } else { rng.pick(&dirs).clone() };
        let mut leaf = rng.pick(NAMES).to_string();
        if rng.chance(10) {
            leaf = leaf.repeat(30);
        }
        let path = if parent.is_empty() { leaf } else { format!("{}/{}", parent, leaf) };
        if path.len() > 400 || !paths.insert(path.clone()) {
            continue;
        }
        let depth = path.matches('/').count();
        match rng.below(5) {
            0 => {
                let mode = *rng.pick(&[0o755, 0o700, 0o750]);
                let name = if rng.chance(70) { format!("{}/", path) } else { path.clone() };
                named(rng, &mut out, &mut headers, &name, h(b"", b'5', mode), b"");
                dirs.push(path.clone());
                expected.push((path, mode, Kind::Dir));
            }
            1 | 2 => {
                let mode = *rng.pick(&[0o644, 0o755, 0o600, 0o400, 0o777]);
                let data: Vec<u8> = (0..rng.below(1200)).map(|_| rng.next() as u8).collect();
                named(rng, &mut out, &mut headers, &path, H { size: data.len() as u64, ..h(b"", b'0', mode) }, &data);
                files.push((path.clone(), mode, data.clone()));
                expected.push((path, mode, Kind::File(data)));
            }
            3 => {
                let all: Vec<&String> = dirs.iter().chain(files.iter().map(|f| &f.0)).collect();
                if all.is_empty() {
                    paths.remove(&path);
                    continue;
                }
                let target = format!("{}{}", "../".repeat(depth), rng.pick(&all));
                let link = target.as_bytes();
                if link.len() <= 100 {
                    named(rng, &mut out, &mut headers, &path, H { link, ..h(b"", b'2', 0o777) }, b"");
                } else {
                    let p = path.clone();
                    header_at(&mut out, &mut headers, |o| t::pax(o, b'x', &[(b"path", p.as_bytes()), (b"linkpath", link)]));
                    header_at(&mut out, &mut headers, |o| t::link(o, b"x", b'2', b""));
                }
                expected.push((path, 0o777, Kind::Link(target)));
            }
            _ => {
                if files.is_empty() || path.len() > 100 {
                    paths.remove(&path);
                    continue;
                }
                let (target, mode, data) = rng.pick(&files).clone();
                if target.len() > 100 {
                    let mut long = target.clone().into_bytes();
                    long.push(0);
                    header_at(&mut out, &mut headers, |o| t::long(o, b'K', &long));
                    let p = path.clone();
                    header_at(&mut out, &mut headers, |o| t::link(o, p.as_bytes(), b'1', b""));
                } else {
                    let p = path.clone();
                    header_at(&mut out, &mut headers, |o| t::link(o, p.as_bytes(), b'1', target.as_bytes()));
                }
                expected.push((path, mode, Kind::File(data)));
            }
        }
    }
    t::finish(&mut out);
    if rng.chance(20) {
        out.resize(out.len() + BLOCK * rng.below(20), 0);
    }
    expected.sort_by(|a, b| a.0.cmp(&b.0));
    Generated { bytes: out, headers, expected: Some(expected) }
}

/// Hostile names, kinds, modes, links and meta headers; no expectation.
fn gen_wild(rng: &mut Rng) -> Generated {
    const BAD: &[&[u8]] = &[
        b"/abs", b"..", b"a/../b", b"a//b", b"./a", b"a/", b"", b"\xff", b"a\nb", b"a", b"a/b", b"d/", b"l", b"l/x", b"x",
    ];
    const KINDS: &[u8] = &[b'0', 0, b'5', b'2', b'1', b'x', b'g', b'L', b'K', b'3', b'6', b'7', b'S'];
    const MODES: &[u32] = &[0o644, 0o755, 0o4755, 0o2755, 0o1777, 0o100644, 0o777, 0];
    let mut out = Vec::new();
    let mut headers = Vec::new();
    if rng.chance(30) {
        header_at(&mut out, &mut headers, |o| {
            t::dir(o, b"d/");
            t::file(o, b"d/x", 0o644, b"data");
        });
    }
    for _ in 0..rng.below(8) {
        let kind = *rng.pick(KINDS);
        let name = *rng.pick(BAD);
        let link = *rng.pick(BAD);
        let mode = *rng.pick(MODES);
        let data: Vec<u8> = match kind {
            b'x' | b'g' => {
                let mut d = Vec::new();
                for _ in 0..rng.below(3) {
                    let key: &[u8] = rng.pick(&[&b"path"[..], b"linkpath", b"size", b"mtime", b"GNU.sparse.map", b"comment", b"hdrcharset"]);
                    let value: &[u8] = rng.pick(&[&b"a"[..], b"../x", b"5", b"", b"BINARY", b"l"]);
                    d.extend_from_slice(&t::record(key, value));
                }
                d
            }
            b'L' | b'K' => {
                let mut d = name.to_vec();
                if rng.chance(80) {
                    d.push(0);
                }
                d
            }
            _ => (0..rng.below(600)).map(|_| rng.next() as u8).collect(),
        };
        let size = if rng.chance(90) { data.len() as u64 } else { rng.below(2000) as u64 };
        header_at(&mut out, &mut headers, |o| {
            o.extend_from_slice(&t::header(&H { name, kind, mode, size, link, gnu: rng.chance(30), ..FILE }));
            o.extend_from_slice(&data);
            o.resize(o.len().div_ceil(BLOCK) * BLOCK, 0);
        });
    }
    if rng.chance(90) {
        t::finish(&mut out);
    }
    Generated { bytes: out, headers, expected: None }
}

fn check_archive(input: &[u8], archive: &Archive) -> Result<(), String> {
    let entries = archive.entries();
    if entries.len() > MAX_ENTRIES {
        return Err(String::from("too many entries accepted"));
    }
    let range = input.as_ptr_range();
    let mut total = 0usize;
    for (i, e) in entries.iter().enumerate() {
        if !valid_path(&e.path) || e.mode > 0o777 || i > 0 && entries[i - 1].path >= e.path {
            return Err(format!("bad entry accepted: {:?}", e.path));
        }
        match &e.content {
            Content::File(data) => {
                let r = data.as_ptr_range();
                if !data.is_empty() && (r.start < range.start || r.end > range.end) {
                    return Err(String::from("file data outside the input"));
                }
                total += data.len();
            }
            Content::Symlink(target) => {
                if target.starts_with('/') || target.is_empty() || e.mode != 0o777 {
                    return Err(format!("bad link accepted: {:?}", target));
                }
                total += target.len();
            }
            Content::Directory => {}
        }
    }
    if total > MAX_UNPACKED {
        return Err(String::from("unpacked limit exceeded"));
    }
    let tree: BTreeMap<String, Node> = entries
        .iter()
        .map(|e| {
            let node = match &e.content {
                Content::File(_) => Node::File,
                Content::Directory => Node::Dir,
                Content::Symlink(target) => Node::Link(target.clone()),
            };
            (e.path.clone(), node)
        })
        .collect();
    for path in tree.keys() {
        if let Some((parent, _)) = path.rsplit_once('/') {
            if tree.get(parent) != Some(&Node::Dir) {
                return Err(format!("entry below a missing or non-directory parent accepted: {:?}", path));
            }
        }
    }
    if reference(&tree).is_err() {
        return Err(String::from("a link the reference refuses was accepted"));
    }
    Ok(())
}

fn as_expected(archive: &Archive) -> Vec<(String, u32, Kind)> {
    archive
        .entries()
        .iter()
        .map(|e| {
            let kind = match &e.content {
                Content::File(d) => Kind::File(d.to_vec()),
                Content::Directory => Kind::Dir,
                Content::Symlink(s) => Kind::Link(s.clone()),
            };
            (e.path.clone(), e.mode, kind)
        })
        .collect()
}

pub(super) fn archives(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut g = if rng.chance(60) { gen_valid(rng) } else { gen_wild(rng) };
        let mutated = i % 2 == 1;
        if mutated {
            if rng.chance(50) && !g.headers.is_empty() {
                // Edit header fields and keep the checksum right.
                let at = *rng.pick(&g.headers);
                for _ in 0..1 + rng.below(3) {
                    let field = *rng.pick(&[0usize, 100, 124, 156, 157, 257, 263, 345]);
                    let byte = *rng.pick(&[0u8, b'/', b'.', b'0', b'7', b' ', 0x80, b'x', b'L', b'5', b'2', b'1']);
                    g.bytes[at + field + rng.below(8)] = byte;
                }
                t::fix_checksum(&mut g.bytes[at..at + BLOCK]);
            } else {
                mutate(rng, &mut g.bytes);
            }
        }
        let first = Archive::parse(&g.bytes);
        let second = Archive::parse(&g.bytes);
        let same = match (&first, &second) {
            (Ok(a), Ok(b)) => a.entries() == b.entries(),
            (Err(a), Err(b)) => a == b,
            _ => false,
        };
        if !same {
            return Err(format!("tar nondeterministic: {}", hex(&g.bytes)));
        }
        if let Ok(archive) = &first {
            *accepted += 1;
            check_archive(&g.bytes, archive).map_err(|e| format!("tar: {} (input {})", e, hex(&g.bytes)))?;
        }
        if let (false, Some(expected)) = (mutated, &g.expected) {
            match &first {
                Ok(archive) if as_expected(archive) == *expected => {}
                other => {
                    return Err(format!("tar: generated archive gave {:?}, input {}", other.as_ref().map(|_| ()), hex(&g.bytes)))
                }
            }
        }
        if i % 16 == 0 && tar::decompress(&spam::gzip::encode(&g.bytes)).as_deref() != Ok(&g.bytes[..]) {
            return Err(format!("tar: gzip layer changed the bytes: {}", hex(&g.bytes)));
        }
    }
    Ok(())
}

pub(super) fn pax(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    const KEYS: &[&[u8]] = &[b"path", b"linkpath", b"size", b"mtime", b"uid", b"SCHILY.xattr.user.a", b"GNU.sparse.size", b"hdrcharset", b"comment", b"k"];
    const VALUES: &[&[u8]] = &[b"a/b", b"", b"12", b"01", b"\xff", b"x\ny", b"ISO-IR 10646 2000 UTF-8", b"\0", b"../x"];
    for i in 0..count {
        let mut input = Vec::new();
        for _ in 0..rng.below(5) {
            input.extend_from_slice(&t::record(rng.pick(KEYS), rng.pick(VALUES)));
        }
        if i % 2 == 1 {
            mutate(rng, &mut input);
        }
        let first = tar_pax::records(&input);
        if first != tar_pax::records(&input) {
            return Err(format!("pax nondeterministic: {}", hex(&input)));
        }
        let global = rng.chance(30);
        let parsed = tar_pax::parse(&input, global);
        if parsed != tar_pax::parse(&input, global) {
            return Err(format!("pax interpretation nondeterministic: {}", hex(&input)));
        }
        if let Ok(records) = &first {
            *accepted += 1;
            // A length is not always unique (9 and 10 both fit an 8-byte rest), so
            // compare the records, not the bytes.
            let mut again = Vec::new();
            for r in records {
                again.extend_from_slice(&t::record(r.key.as_bytes(), r.value));
            }
            if tar_pax::records(&again).as_ref() != Ok(records) {
                return Err(format!("pax records do not write back: {}", hex(&input)));
            }
        }
        if let Ok(x) = &parsed {
            let bad = |s: &Option<String>| s.as_ref().is_some_and(|s| s.is_empty() || s.contains('\0'));
            if bad(&x.path) || bad(&x.linkpath) || global && (x.path.is_some() || x.size.is_some()) {
                return Err(format!("pax accepted a bad value: {}", hex(&input)));
            }
        }
    }
    Ok(())
}

// ---------------------------------------------------------------- diff writer

fn gen_text(rng: &mut Rng) -> Vec<String> {
    const LINES: &[&str] = &["a\n", "b\n", "c\n", "d\n", "\u{e9}\n", "\n", " x\n", "-y\n", "+z\n", "@@ w\n"];
    let mut lines: Vec<String> = (0..rng.below(16)).map(|_| rng.pick(LINES).to_string()).collect();
    if rng.chance(20) {
        if let Some(last) = lines.last_mut() {
            if last.len() > 1 {
                last.pop();
            }
        }
    }
    lines
}

fn edit(rng: &mut Rng, old: &[String]) -> Vec<String> {
    let mut new: Vec<String> = Vec::new();
    for line in old {
        match rng.below(6) {
            0 => {}
            1 => new.push(String::from("new\n")),
            2 => {
                new.push(line.clone());
                new.push(String::from("added\n"));
            }
            _ => new.push(line.clone()),
        }
    }
    if rng.chance(30) {
        new.push(String::from("tail\n"));
    }
    // Only the last line may lack its line feed.
    let n = new.len();
    for line in new.iter_mut().take(n.saturating_sub(1)) {
        if !line.ends_with('\n') {
            line.push('\n');
        }
    }
    if rng.chance(15) {
        if let Some(last) = new.last_mut() {
            if last.ends_with('\n') && last.len() > 1 {
                last.pop();
            }
        }
    }
    new
}

/// An LCS edit script: (kind, text, old lines before, new lines before).
fn script<'a>(old: &'a [String], new: &'a [String]) -> Vec<(u8, &'a str, usize, usize)> {
    let (n, m) = (old.len(), new.len());
    let mut table = alloc::vec![0usize; (n + 1) * (m + 1)];
    for i in (0..n).rev() {
        for j in (0..m).rev() {
            table[i * (m + 1) + j] = if old[i] == new[j] {
                table[(i + 1) * (m + 1) + j + 1] + 1
            } else {
                table[(i + 1) * (m + 1) + j].max(table[i * (m + 1) + j + 1])
            };
        }
    }
    let (mut i, mut j) = (0, 0);
    let mut ops = Vec::new();
    while i < n || j < m {
        if i < n && j < m && old[i] == new[j] {
            ops.push((b' ', old[i].as_str(), i, j));
            i += 1;
            j += 1;
        } else if j < m && (i == n || table[i * (m + 1) + j + 1] >= table[(i + 1) * (m + 1) + j]) {
            ops.push((b'+', new[j].as_str(), i, j));
            j += 1;
        } else {
            ops.push((b'-', old[i].as_str(), i, j));
            i += 1;
        }
    }
    ops
}

fn unified(old: &[String], new: &[String], context: usize, path: &str, rng: &mut Rng) -> Option<String> {
    let ops = script(old, new);
    let mut out = String::new();
    let mut i = 0;
    let mut previous_end = 0;
    let mut any = false;
    while i < ops.len() {
        if ops[i].0 == b' ' {
            i += 1;
            continue;
        }
        let start = i.saturating_sub(context).max(previous_end);
        let mut end = i;
        loop {
            while end < ops.len() && ops[end].0 != b' ' {
                end += 1;
            }
            let mut j = end;
            while j < ops.len() && ops[j].0 == b' ' {
                j += 1;
            }
            if j < ops.len() && j - end <= 2 * context {
                end = j;
            } else {
                end = (end + context).min(ops.len());
                break;
            }
        }
        let old_count = ops[start..end].iter().filter(|o| o.0 != b'+').count();
        let new_count = ops[start..end].iter().filter(|o| o.0 != b'-').count();
        let old_start = ops[start].2 + usize::from(old_count > 0);
        let new_start = ops[start].3 + usize::from(new_count > 0);
        let short = rng.chance(50);
        let range = |s: usize, c: usize| if c == 1 && short { format!("{}", s) } else { format!("{},{}", s, c) };
        let header = format!("@@ -{} +{} @@\n", range(old_start, old_count), range(new_start, new_count));
        out.push_str(&header);
        for op in &ops[start..end] {
            out.push(op.0 as char);
            out.push_str(op.1);
            if !op.1.ends_with('\n') {
                out.push_str("\n\\ No newline at end of file\n");
            }
        }
        any = true;
        previous_end = end;
        i = end;
    }
    if !any {
        return None;
    }
    let (from, to) = match (old.is_empty() && rng.chance(50), new.is_empty() && rng.chance(50)) {
        (true, false) => (String::from("/dev/null"), format!("b/{}", path)),
        (false, true) => (format!("a/{}", path), String::from("/dev/null")),
        _ => (format!("a/{}", path), format!("b/{}", path)),
    };
    Some(format!("--- {}\n+++ {}\n{}", from, to, out))
}

pub(super) fn patches(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut files = Vec::new();
        let mut text = String::new();
        for n in 0..1 + rng.below(3) {
            let old = gen_text(rng);
            let new = edit(rng, &old);
            let context = rng.below(4);
            if let Some(diff) = unified(&old, &new, context, &format!("dir/f{}", n), rng) {
                text.push_str(&diff);
                files.push((old.concat(), new.concat()));
            }
        }
        let mut input = text.into_bytes();
        let mutated = i % 2 == 1;
        if mutated {
            mutate(rng, &mut input);
        }
        let first = patch::parse(&input);
        if first != patch::parse(&input) {
            return Err(format!("patch nondeterministic: {}", hex(&input)));
        }
        match &first {
            Ok(p) => {
                *accepted += 1;
                for (k, f) in p.files.iter().enumerate() {
                    for hunk in &f.hunks {
                        let old = hunk.lines.iter().filter(|l| !matches!(l, Line::Add(_))).count();
                        let new = hunk.lines.iter().filter(|l| !matches!(l, Line::Remove(_))).count();
                        if old != hunk.old_count || new != hunk.new_count {
                            return Err(format!("patch hunk counts disagree: {}", hex(&input)));
                        }
                    }
                    let old = files.get(k).map_or("", |f| f.0.as_str());
                    let result = apply_file(old, f);
                    if !mutated && result.as_deref() != Ok(files[k].1.as_str()) {
                        return Err(format!("patch did not apply exactly ({:?}): {}", result, hex(&input)));
                    }
                }
            }
            Err(e) if !mutated && !files.is_empty() => {
                return Err(format!("generated patch refused ({:?}): {}", e, hex(&input)));
            }
            Err(_) => {}
        }
    }
    Ok(())
}
