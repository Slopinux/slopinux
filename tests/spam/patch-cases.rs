//! Stage 8 #11 part 2 (D-129): hand-made unified diffs. Every malformed patch must
//! give its defined error and line; hunks apply only exactly. No filesystem access
//! (the tree side is tested by scripts/tests/spam-archive-test.py).
use super::Checks;
use alloc::format;
use alloc::string::String;
use spam::patch::{self, Change, ErrorKind as K, Line};
use spam::patch_apply::{apply_file, Problem};

/// Apply a one-file patch to `old` in memory.
fn applied(diff: &str, old: &str) -> Result<String, Problem> {
    let p = patch::parse(diff.as_bytes()).map_err(|_| Problem::Io(-1))?;
    apply_file(old, &p.files[0])
}

fn parse_err(diff: &[u8]) -> Option<(K, usize)> {
    patch::parse(diff).err().map(|e| (e.kind, e.line))
}

const MODIFY: &str = "--- a/f\t2026-01-01 00:00:00.000000000 +0000\n+++ b/f\t2026-01-01 00:00:01.000000000 +0000\n@@ -1,3 +1,3 @@\n a\n-b\n+B\n c\n";

fn valid(c: &mut Checks) {
    let p = patch::parse(MODIFY.as_bytes());
    c.check(
        matches!(&p, Ok(p) if p.files.len() == 1 && p.files[0].path == "f" && p.files[0].change == Change::Modify
            && p.files[0].hunks[0].lines == [Line::Context("a\n"), Line::Remove("b\n"), Line::Add("B\n"), Line::Context("c\n")]),
        "patch: a modification with timestamps parses",
    );
    c.check(applied(MODIFY, "a\nb\nc\n").as_deref() == Ok("a\nB\nc\n"), "patch: exact hunk applies");
    c.check(applied(MODIFY, "a\nb\nc\nd\n").as_deref() == Ok("a\nB\nc\nd\n"), "patch: lines after the hunk are kept");
    c.check(applied(MODIFY, "x\na\nb\nc\n") == Err(Problem::Mismatch(1)), "patch: no offset (a line before)");
    c.check(applied(MODIFY, "a\nb\nC\n") == Err(Problem::Mismatch(1)), "patch: no fuzz (one context line differs)");
    c.check(applied(MODIFY, "a\nb\n") == Err(Problem::Mismatch(1)), "patch: no match past the end");
    c.check(applied(MODIFY, "a\r\nb\r\nc\r\n") == Err(Problem::Mismatch(1)), "patch: CR LF is not LF");
    c.check(applied(MODIFY, "a\nb\nc") == Err(Problem::Mismatch(1)), "patch: a missing final line feed is a difference");
    let two = "--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n-1\n+one\n 2\n@@ -5,2 +5,3 @@\n 5\n-6\n+six\n+seven\n";
    c.check(
        applied(two, "1\n2\n3\n4\n5\n6\n7\n").as_deref() == Ok("one\n2\n3\n4\n5\nsix\nseven\n7\n"),
        "patch: two hunks at their stated lines",
    );
    c.check(applied(two, "1\n2\n3\n4\nx\n6\n7\n") == Err(Problem::Mismatch(2)), "patch: the failing hunk is named");
    let omitted = "--- a/f\n+++ b/f\n@@ -2 +2 @@\n-b\n+B\n";
    c.check(applied(omitted, "a\nb\nc\n").as_deref() == Ok("a\nB\nc\n"), "patch: omitted counts are 1");
    let insert = "--- a/f\n+++ b/f\n@@ -1,0 +2 @@\n+new\n";
    c.check(applied(insert, "a\nb\n").as_deref() == Ok("a\nnew\nb\n"), "patch: zero-count hunk inserts after its line");
    let front = "--- a/f\n+++ b/f\n@@ -0,0 +1 @@\n+top\n";
    c.check(applied(front, "a\n").as_deref() == Ok("top\na\n"), "patch: insertion before line 1");
    let create = "--- /dev/null\n+++ b/dir/new\n@@ -0,0 +1,2 @@\n+x\n+y\n";
    let p = patch::parse(create.as_bytes());
    c.check(
        matches!(&p, Ok(p) if p.files[0].path == "dir/new" && p.files[0].change == Change::Create(0o644)),
        "patch: creation from /dev/null with mode 0644",
    );
    c.check(applied(create, "").as_deref() == Ok("x\ny\n"), "patch: creation content");
    let delete = "--- a/old\n+++ /dev/null\n@@ -1,2 +0,0 @@\n-x\n-y\n";
    c.check(applied(delete, "x\ny\n").as_deref() == Ok(""), "patch: deletion removes everything");
    c.check(applied(delete, "x\ny\nz\n") == Err(Problem::NotEmpty), "patch: deletion must remove the whole file");
    c.check(applied(delete, "x\nY\n") == Err(Problem::Mismatch(1)), "patch: deletion content must match");
    let no_newline = "--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n a\n-b\n\\ No newline at end of file\n+c\n\\ No newline at end of file\n";
    c.check(applied(no_newline, "a\nb").as_deref() == Ok("a\nc"), "patch: no newline on both sides");
    c.check(applied(no_newline, "a\nb\n") == Err(Problem::Mismatch(1)), "patch: no-newline line needs a file without one");
    let add_newline = "--- a/f\n+++ b/f\n@@ -1 +1 @@\n-b\n\\ No newline at end of file\n+b\n";
    c.check(applied(add_newline, "b").as_deref() == Ok("b\n"), "patch: adds the final line feed");
    let drop_newline = "--- a/f\n+++ b/f\n@@ -1 +1 @@\n-b\n+b\n\\ No newline at end of file\n";
    c.check(applied(drop_newline, "b\n").as_deref() == Ok("b"), "patch: removes the final line feed");
    c.check(applied(drop_newline, "b\nc\n") == Err(Problem::Mismatch(1)), "patch: an unterminated line must end the file");
    let git = "diff --git a/s/x.c b/s/x.c\nindex 0123abc..4567def 100644\n--- a/s/x.c\n+++ b/s/x.c\n@@ -1 +1 @@\n-a\n+b\n\
               diff --git a/s/new.sh b/s/new.sh\nnew file mode 100755\nindex 0000000..89abcde\n--- /dev/null\n+++ b/s/new.sh\n@@ -0,0 +1 @@\n+echo\n\
               diff --git a/gone b/gone\ndeleted file mode 100644\nindex 89abcde..0000000\n--- a/gone\n+++ /dev/null\n@@ -1 +0,0 @@\n-bye\n";
    let p = patch::parse(git.as_bytes());
    c.check(
        matches!(&p, Ok(p) if p.files.len() == 3 && p.files[1].change == Change::Create(0o755)
            && p.files[2].change == Change::Delete && p.files[0].path == "s/x.c"),
        "patch: git sections with index, new and deleted file modes",
    );
    let section = "--- a/f\n+++ b/f\n@@ -1 +1 @@ int main(void)\n-a\n+b\n";
    c.check(applied(section, "a\n").as_deref() == Ok("b\n"), "patch: text after @@ is ignored");
    let utf8 = "--- a/f\n+++ b/f\n@@ -1 +1 @@\n-\u{e9}\n+\u{e8}\n";
    c.check(applied(utf8, "\u{e9}\n").as_deref() == Ok("\u{e8}\n"), "patch: UTF-8 lines");
}

fn errors(c: &mut Checks) {
    let long_line = format!("--- a/f\n+++ b/f\n@@ -1 +1 @@\n-{}\n+b\n", "x".repeat(65536));
    let too_big = "x".repeat(4 * 1024 * 1024 + 1);
    let cases: &[(&[u8], K, usize, &str)] = &[
        (b"", K::Empty, 1, "empty patch"),
        (b"hello\n", K::Garbage, 1, "text only"),
        (b"From: x\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::Garbage, 1, "text before the first file"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n-- \n2.40\n", K::Garbage, 6, "text after the last file"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b", K::Unterminated, 5, "no final line feed"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\0\n+b\n", K::Binary, 4, "NUL byte"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-\xe9\n+b\n", K::Encoding, 4, "Latin-1 byte"),
        (long_line.as_bytes(), K::Limit, 4, "line too long"),
        (too_big.as_bytes(), K::Limit, 1, "patch too large"),
        (b"--- a/f\n@@ -1 +1 @@\n-a\n+b\n", K::Header, 2, "--- without +++"),
        (b"--- a/f\n", K::Header, 2, "--- at the end"),
        (b"--- \n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::Header, 1, "empty name"),
        (b"--- \"a/f\"\n+++ \"b/f\"\n@@ -1 +1 @@\n-a\n+b\n", K::Header, 1, "quoted name"),
        (b"--- a/f \n+++ b/f \n@@ -1 +1 @@\n-a\n+b\n", K::Header, 1, "name ends with a space"),
        (b"--- f\n+++ f\n@@ -1 +1 @@\n-a\n+b\n", K::Path, 2, "nothing left after stripping"),
        (b"--- /etc/passwd\n+++ /etc/passwd\n@@ -1 +1 @@\n-a\n+b\n", K::Path, 2, "absolute name"),
        (b"--- a/../x\n+++ b/../x\n@@ -1 +1 @@\n-a\n+b\n", K::Path, 2, "dot-dot after stripping"),
        (b"--- a/./x\n+++ b/./x\n@@ -1 +1 @@\n-a\n+b\n", K::Path, 2, "dot after stripping"),
        (b"--- a//x\n+++ b//x\n@@ -1 +1 @@\n-a\n+b\n", K::Path, 2, "empty component"),
        (b"--- a/x\n+++ b/y\n@@ -1 +1 @@\n-a\n+b\n", K::Rename, 2, "rename"),
        (b"--- /dev/null\n+++ /dev/null\n@@ -0,0 +1 @@\n+b\n", K::DevNull, 2, "both /dev/null"),
        (b"--- a/f\n+++ b/f\n", K::NoHunks, 1, "no hunk"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1\n-a\n+b\n", K::HunkHeader, 3, "unclosed @@"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@x\n-a\n+b\n", K::HunkHeader, 3, "text glued to @@"),
        (b"--- a/f\n+++ b/f\n@@ -01 +1 @@\n-a\n+b\n", K::HunkHeader, 3, "leading zero"),
        (b"--- a/f\n+++ b/f\n@@ -1,1000000000 +1 @@\n-a\n+b\n", K::HunkHeader, 3, "ten-digit count"),
        (b"--- a/f\n+++ b/f\n@@ -0,1 +1 @@\n-a\n+b\n", K::HunkHeader, 3, "start 0 with lines"),
        (b"--- a/f\n+++ b/f\n@@ -1,0 +1,0 @@\n", K::HunkHeader, 3, "empty hunk"),
        (b"--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n-a\n+b\n", K::Hunk, 6, "hunk ends early"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n-b\n+b\n", K::Hunk, 5, "more removals than stated"),
        (b"--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n a\n\n-b\n+c\n", K::Hunk, 5, "empty context line"),
        (b"--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n a\n*b\n", K::Hunk, 5, "unknown line kind"),
        (b"--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n a\n\xc3\xa9\n", K::Hunk, 5, "non-ASCII line kind"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n\\ No newline at end of file\n-a\n+b\n", K::NoNewline, 4, "marker first"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n\\ No newline\n+b\n", K::NoNewline, 5, "other marker text"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n\\ No newline at end of file\n\\ No newline at end of file\n+b\n", K::NoNewline, 6, "two markers"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-ab\n\\ No newline at end of file\n\\ No newline at end of file\n+b\n", K::NoNewline, 6, "two markers after a longer line"),
        (b"--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n-a\n\\ No newline at end of file\n-b\n+c\n+d\n", K::NoNewline, 6, "old line after the old end"),
        (b"--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n a\n\\ No newline at end of file\n+c\n-b\n", K::NoNewline, 6, "line after an unterminated context line"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-\n\\ No newline at end of file\n+b\n", K::NoNewline, 5, "unterminated empty line"),
        (b"--- a/f\n+++ b/f\n@@ -5 +5 @@\n-a\n+b\n@@ -2 +2 @@\n-a\n+b\n", K::Order, 6, "hunks out of order"),
        (b"--- a/f\n+++ b/f\n@@ -1,2 +1,2 @@\n-a\n-b\n+c\n+d\n@@ -2 +2 @@\n-b\n+e\n", K::Order, 8, "overlapping hunks"),
        (b"--- a/f\n+++ b/f\n@@ -1 +2 @@\n-a\n+b\n", K::Order, 3, "new start offset"),
        (b"--- a/f\n+++ b/f\n@@ -2,0 +3 @@\n+X\n@@ -2,0 +4 @@\n+Y\n", K::Order, 5, "two hunks at one position"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1,2 @@\n-a\n+b\n+c\n@@ -5 +5 @@\n-a\n+b\n", K::Order, 7, "second new start ignores the first hunk"),
        (b"--- /dev/null\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::Change, 3, "creation with old lines"),
        (b"--- /dev/null\n+++ b/f\n@@ -0,0 +1 @@\n+a\n@@ -0,0 +1 @@\n+b\n", K::Change, 3, "creation with two hunks"),
        (b"--- a/f\n+++ /dev/null\n@@ -1 +1 @@\n-a\n+b\n", K::Change, 3, "deletion with new lines"),
        (b"--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n--- a/f\n+++ b/f\n@@ -3 +3 @@\n-a\n+b\n", K::Duplicate, 6, "same file twice"),
        (b"diff --git a/f b/f\nold mode 100644\nnew mode 100755\n", K::Unsupported, 2, "mode change"),
        (b"diff --git a/f b/g\nsimilarity index 90%\nrename from f\nrename to g\n", K::Unsupported, 2, "rename"),
        (b"diff --git a/f b/f\nindex 0123abc..4567def 100644\nGIT binary patch\nliteral 3\n", K::Unsupported, 3, "binary patch"),
        (b"Binary files a/f and b/f differ\n", K::Unsupported, 1, "binary files"),
        (b"diff --git a/l b/l\nindex 0123abc..4567def 120000\n--- a/l\n+++ b/l\n@@ -1 +1 @@\n-a\n+b\n", K::Unsupported, 2, "symbolic link mode"),
        (b"diff --git a/f b/f\nnew file mode 100600\n--- /dev/null\n+++ b/f\n@@ -0,0 +1 @@\n+a\n", K::Unsupported, 2, "new file mode not a git file mode"),
        (b"diff --git a/f b/f\nnew file mode 100644\nindex 0000000..e69de29\n", K::GitHeader, 4, "empty file creation"),
        (b"diff --git a/f b/f\nindex 0123abc..4567def 100644\n--- a/f\n+++ b/f\n", K::NoHunks, 3, "git section without hunks"),
        (b"diff --git a/f b/f\nindex 0123ABC..4567def\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::GitHeader, 2, "upper-case hash"),
        (b"diff --git a/f b/f\nfoo bar\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::GitHeader, 2, "unknown git header"),
        (b"diff --git a/f b/f\n--- x/f\n+++ y/f\n@@ -1 +1 @@\n-a\n+b\n", K::GitHeader, 2, "git names without a/ b/"),
        (b"diff --git a/g b/g\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::GitHeader, 2, "diff --git names differ"),
        (b"diff --git a/f b/f\n--- /dev/null\n+++ b/f\n@@ -0,0 +1 @@\n+a\n", K::GitHeader, 2, "creation without new file mode"),
        (b"diff --git a/f b/f\nnew file mode 100644\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::GitHeader, 3, "new file mode on a change"),
        (b"diff --git a/f b/f\nindex 1..2\nindex 1..2\n--- a/f\n+++ b/f\n@@ -1 +1 @@\n-a\n+b\n", K::GitHeader, 3, "two index lines"),
    ];
    for (input, kind, line, what) in cases {
        let got = parse_err(input);
        c.check(got == Some((*kind, *line)), &format!("patch: {} gives {:?} at line {} (got {:?})", what, kind, line, got));
    }
}

pub(super) fn run(c: &mut Checks) {
    valid(c);
    errors(c);
}
