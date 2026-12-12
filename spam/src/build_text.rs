//! Plain messages for the refusals `spam build` reports about a source archive
//! or a patch (D-133): what is wrong, in words, never a Rust type's debug form;
//! and the one rule that keeps hostile text (the build log, names from the build
//! tree, `payload/`, an archive, a patch or a recipe) from sending control
//! sequences to the user's terminal.
use crate::gzip;
use crate::patch::{self, ErrorKind};
use crate::patch_apply::{self, Problem};
use crate::tar;
use crate::tar_pax;
use alloc::format;
use alloc::string::{String, ToString};

fn escaped(bytes: &[u8], lines: bool) -> String {
    let mut text = String::with_capacity(bytes.len());
    for &b in bytes {
        if (0x20..0x7f).contains(&b) || (lines && (b == b'\n' || b == b'\t')) {
            text.push(char::from(b));
        } else {
            text.push_str(&format!("\\x{:02x}", b));
        }
    }
    text
}

/// A name as an error message shows it: every byte that is not printable ASCII
/// (also a tab or a line feed, and every byte of a non-ASCII character) as
/// `\xNN`, the build log's rule.
pub fn shown(name: &str) -> String {
    escaped(name.as_bytes(), false)
}

/// Build log text as standard error shows it: as `shown`, but tabs and line
/// feeds are kept.
pub fn log_text(bytes: &[u8]) -> String {
    escaped(bytes, true)
}

fn gzip_text(e: gzip::Error) -> &'static str {
    match e {
        gzip::Error::Truncated => "the gzip data ends early",
        gzip::Error::Header => "the gzip header is invalid",
        gzip::Error::HeaderCrc => "the gzip header checksum does not match",
        gzip::Error::DataCrc => "the gzip data checksum (CRC32) does not match",
        gzip::Error::Size => "the gzip size field does not match the data",
        gzip::Error::TrailingData => "there are bytes after the gzip data",
        gzip::Error::OutputLimit => "the uncompressed data exceeds its size limit",
        gzip::Error::BlockType
        | gzip::Error::StoredLength
        | gzip::Error::BadTree
        | gzip::Error::BadCode
        | gzip::Error::BadRepeat
        | gzip::Error::MissingEnd
        | gzip::Error::BadDistance => "the compressed (deflate) data is corrupt",
    }
}

fn pax_text(e: tar_pax::Error) -> &'static str {
    match e {
        tar_pax::Error::Limit => "it is too large",
        tar_pax::Error::Length => "a record's length is malformed",
        tar_pax::Error::Syntax => "a record is malformed",
        tar_pax::Error::Duplicate => "a key appears twice",
        tar_pax::Error::Key => "a key is unknown or not supported",
        tar_pax::Error::Value => "a path, link name or size is malformed",
    }
}

/// Why a source archive is refused, or why unpacking it failed.
pub fn archive(e: tar::Error) -> String {
    let text = match e {
        tar::Error::Limit => "an archive, entry or total size limit is exceeded",
        tar::Error::Compression(g) => gzip_text(g),
        tar::Error::Truncated => "the archive ends early (inside a header, its data or before the end marker)",
        tar::Error::Checksum => "a header's checksum does not match",
        tar::Error::Magic => "a header is not a POSIX ustar or GNU tar header",
        tar::Error::Number => "a header holds a malformed number (mode, size or checksum)",
        tar::Error::EntryType => {
            "an entry is not a file, directory, symbolic link or hard link (devices, FIFOs, sparse files and other types are refused)"
        }
        tar::Error::Pax(p) => return format!("a pax extended header is refused: {}", pax_text(p)),
        tar::Error::LongName => "a GNU long name or long link name is malformed",
        tar::Error::Meta => "an extended header or long name is repeated, misplaced or contradicts its entry",
        tar::Error::Path => {
            "an entry's name is not a canonical relative path (absolute, '..', '.', empty components, control characters or too long)"
        }
        tar::Error::Size => "a directory or link entry has a non-zero size",
        tar::Error::Mode => "an entry has set-user-ID, set-group-ID or sticky bits",
        tar::Error::HardLink => "a hard link does not point to an earlier regular file of the archive",
        tar::Error::Symlink => "a symbolic link is absolute, malformed or leads outside the archive",
        tar::Error::Duplicate => "the same path appears twice",
        tar::Error::Parent => "an entry's parent is not a directory of the archive",
        tar::Error::TrailingData => "there are non-zero bytes after the end of the archive",
        tar::Error::Destination => "the destination name or time is invalid",
        tar::Error::Io(n) => return format!("a filesystem error (errno {})", n),
    };
    text.to_string()
}

fn patch_kind(k: ErrorKind) -> &'static str {
    match k {
        ErrorKind::Limit => "the patch, a line, a number, the files or the hunks exceed their limit",
        ErrorKind::Binary => "a NUL byte (binary data)",
        ErrorKind::Encoding => "not UTF-8",
        ErrorKind::Unterminated => "the last line does not end with a line feed",
        ErrorKind::Empty => "the patch changes no file",
        ErrorKind::Garbage => "a line that is not part of a diff",
        ErrorKind::Header => "a malformed --- or +++ line",
        ErrorKind::Path => "a file name that is absolute or not a canonical relative path",
        ErrorKind::Rename => "the old and new names differ (renames and copies are not supported)",
        ErrorKind::DevNull => "both names are /dev/null",
        ErrorKind::Unsupported => "a binary patch, a mode change, a rename or a copy (not supported)",
        ErrorKind::GitHeader => "a malformed diff --git section",
        ErrorKind::HunkHeader => "a malformed @@ line, or a hunk that changes nothing",
        ErrorKind::Hunk => "a hunk line that is not context, removal or addition, or a hunk of the wrong length",
        ErrorKind::NoNewline => "a misplaced or malformed \\ No newline at end of file",
        ErrorKind::Order => "hunks that overlap, are out of order or have inconsistent line numbers",
        ErrorKind::Change => "a creation or deletion that is not one whole-file hunk",
        ErrorKind::Duplicate => "the same file twice",
        ErrorKind::NoHunks => "a file without any hunk",
    }
}

fn problem_text(p: Problem) -> String {
    let text = match p {
        Problem::Missing => "the file or a directory above it does not exist",
        Problem::Exists => "a file to be created already exists",
        Problem::NotDirectory => "a directory on the way is a symbolic link or not a directory",
        Problem::NotRegular => "not a regular file",
        Problem::Linked => "the file has more than one hard link",
        Problem::TooLarge => "the file is too large",
        Problem::Binary => "a NUL byte (not a text file)",
        Problem::Encoding => "not UTF-8 (not a text file)",
        Problem::Mismatch(h) => return format!("hunk {} does not match the file at its stated lines", h),
        Problem::NotEmpty => "a deletion that does not remove the whole content",
        Problem::Io(n) => return format!("it could not be read (errno {})", n),
    };
    text.to_string()
}

/// Why patch `name` was not applied, as "patch NAME ...".
pub fn patch(name: &str, e: patch_apply::Error) -> String {
    match e {
        patch_apply::Error::Patch(patch::Error { kind, line }) => {
            format!("patch {} is refused at line {}: {}", name, line, patch_kind(kind))
        }
        patch_apply::Error::File { path, problem } => {
            format!("patch {} does not apply: {}: {}", name, shown(&path), problem_text(problem))
        }
        patch_apply::Error::Limit => format!("patch {} does not apply: the new contents together exceed the size limit", name),
        patch_apply::Error::Time => format!("patch {} does not apply: the time does not fit a timestamp", name),
        patch_apply::Error::Io(n) => format!("patch {} could not be applied: a filesystem error (errno {})", name, n),
    }
}
