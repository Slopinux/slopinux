//! Tab completion of literal command and path prefixes (D-040). The draft is never
//! expanded or evaluated: the word scanner only walks preceding quotes and
//! substitutions to find where the word at the cursor starts.

use alloc::vec::Vec;

use sloplibc::fs::{self, ReadDir, X_OK};

use crate::parse::fd_number;
use crate::shell::{at, one_of, Shell, DEFAULT_PATH};
use crate::variables;
use crate::word::scan_word;

const COMPLETE_NAME: usize = 256;
const COMPLETE_PATH: usize = 4096;

#[derive(Default, Clone)]
struct Matches {
    name: Vec<u8>,
    common: usize,
    found: bool,
    multiple: bool,
    directory: bool,
}

impl Matches {
    fn add(&mut self, name: &[u8], directory: bool) {
        if !self.found {
            self.name = name.to_vec();
            self.common = name.len();
            self.found = true;
            self.directory = directory;
        } else if self.name != name {
            self.multiple = true;
            let mut i = 0;
            while i < self.common && self.name.get(i) == name.get(i) {
                i += 1;
            }
            self.common = i;
        }
    }
}

fn literal_byte(byte: u8) -> bool {
    byte >= b' ' && byte != 127
}

fn usable_name(name: &[u8], prefix: &[u8]) -> bool {
    if (name.first() == Some(&b'.') && prefix.first() != Some(&b'.'))
        || name == b"."
        || name == b".."
        || !name.starts_with(prefix)
    {
        return false;
    }
    name.iter().all(|&c| literal_byte(c))
}

/// Adds the names in `directory` (the current one if empty) that start with
/// `prefix`. A command must be an executable regular file; with an explicit path it
/// may also be a directory. A directory that cannot be read completely adds nothing.
fn directory_matches(matches: &mut Matches, directory: &[u8], prefix: &[u8], command: bool, path_search: bool) {
    if directory.len() >= COMPLETE_PATH - COMPLETE_NAME - 1 {
        return;
    }
    let directory: &[u8] = if directory.is_empty() { b"." } else { directory };
    let Ok(mut dir) = ReadDir::open(directory) else {
        return;
    };
    let mut path = directory.to_vec();
    if path.last() != Some(&b'/') {
        path.push(b'/');
    }
    let base = path.len();

    let mut found = matches.clone();
    let read_ok = loop {
        let entry = match dir.next_entry() {
            Ok(Some(entry)) => entry,
            Ok(None) => break true,
            Err(_) => break false,
        };
        if !usable_name(entry.name, prefix) {
            continue;
        }
        path.truncate(base);
        path.extend_from_slice(entry.name);
        let info = fs::stat(&path);
        let is_dir = info.as_ref().is_ok_and(|info| info.is_dir());
        if command
            && (!is_dir || path_search)
            && (!info.is_ok_and(|info| info.is_file()) || fs::access(&path, X_OK).is_err())
        {
            continue;
        }
        found.add(entry.name, is_dir);
    };
    if dir.close().is_ok() && read_ok {
        *matches = found;
    }
}

/// Finds the literal word at the end of `text`: its start, and whether it is in a
/// command position. `None` where nothing is completed (a comment, a here-document,
/// an assignment, a word that does not scan).
fn completion_word(text: &[u8]) -> Option<(usize, bool)> {
    let mut cursor = 0;
    let mut redirect = false;
    let mut command = true;
    while cursor < text.len() {
        let c = text[cursor];
        if c == b'#' {
            return None;
        }
        if c == b' ' || c == b'\t' {
            cursor += 1;
        } else if one_of(c, b"\n;|&()") {
            command = true;
            redirect = false;
            cursor += 1;
        } else if c == b'<' || c == b'>' {
            cursor += 1;
            redirect = true;
            let next = at(text, cursor);
            if next == c || next == b'&' || (c == b'>' && next == b'|') {
                if c == b'<' && next == b'<' {
                    return None; // here-document delimiter or body
                }
                cursor += 1;
            }
        } else {
            let start = cursor;
            let word = scan_word(text, &mut cursor).ok()?;
            if cursor >= text.len() {
                if redirect {
                    command = false;
                }
                if command && word.name_len != 0 {
                    return None;
                }
                return Some((start, command));
            }
            let next = text[cursor];
            if (next == b'<' || next == b'>') && fd_number(&text[start..cursor]).is_some() {
                continue;
            }
            if redirect {
                redirect = false;
            } else if word.name_len == 0 {
                command = false;
            }
        }
    }
    if redirect {
        command = false;
    }
    Some((cursor, command))
}

/// The word with backslashes removed, or `None` if it has quotes, expansions,
/// pattern characters or bytes that cannot be completed.
fn literal_prefix(word: &[u8]) -> Option<Vec<u8>> {
    let mut path = Vec::new();
    let mut i = 0;
    while i < word.len() {
        if path.len() == COMPLETE_PATH - 1 {
            return None;
        }
        let mut c = word[i];
        if c == b'\\' {
            i += 1;
            c = at(word, i);
            if c == b'\n' {
                i += 1;
                continue;
            }
        } else if one_of(c, b"'\"$`~*?[") {
            return None;
        }
        if !literal_byte(c) {
            return None;
        }
        path.push(c);
        i += 1;
    }
    Some(path)
}

fn path_matches(shell: &Shell, matches: &mut Matches, prefix: &[u8]) {
    let path = variables::get(shell, b"PATH").unwrap_or_else(|| DEFAULT_PATH.to_vec());
    for directory in path.split(|&c| c == b':') {
        directory_matches(matches, directory, prefix, true, true);
    }
}

/// The literal input bytes that complete the word ending `text` (the draft up to the
/// cursor), or nothing. Shell syntax in a name is escaped so the completion stays
/// one word; a unique match adds a directory slash, or a space if `add_space`.
pub fn complete(shell: &Shell, text: &[u8], capacity: usize, add_space: bool) -> Vec<u8> {
    let mut out = Vec::new();
    let Some((start, command)) = completion_word(text) else {
        return out;
    };
    let Some(path) = literal_prefix(&text[start..]) else {
        return out;
    };
    let mut matches = Matches::default();
    let slash = path.iter().rposition(|&c| c == b'/');
    let prefix_start = slash.map_or(0, |slash| slash + 1);
    let prefix = &path[prefix_start..];
    if command && slash.is_none() {
        path_matches(shell, &mut matches, prefix);
    } else {
        directory_matches(&mut matches, &path[..prefix_start], prefix, command, false);
    }
    if !matches.found {
        return out;
    }

    for &c in matches.name.get(prefix.len()..matches.common).unwrap_or(&[]) {
        // Escape shell syntax, including '#' or '=' at the start of a word.
        let escape = one_of(c, b" \t;|&<>()'\"$`~*?[]\\#={}!");
        if 1 + usize::from(escape) > capacity - out.len() {
            return Vec::new();
        }
        if escape {
            out.push(b'\\');
        }
        out.push(c);
    }
    if !matches.multiple && (matches.directory || add_space) {
        if out.len() == capacity {
            return Vec::new();
        }
        out.push(if matches.directory { b'/' } else { b' ' });
    }
    out
}
