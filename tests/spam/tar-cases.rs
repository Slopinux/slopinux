//! Stage 8 #11 part 2 (D-129): hand-made tar archives, valid and malformed. Every
//! malformed archive must give its defined error. No filesystem access: the
//! unpacking itself is tested by the host suite (scripts/tests/spam-archive-test.py).
use super::tar_fixture::{self as t, h, H, BLOCK, FILE};
use super::Checks;
use alloc::string::String;
use alloc::vec::Vec;
use alloc::{format, vec};
use spam::tar::{self, Archive, Content, Error};
use spam::tar_pax::{self, Error as Pax};

fn parse(bytes: &[u8]) -> Result<Vec<(String, u32, String)>, Error> {
    let archive = Archive::parse(bytes)?;
    Ok(archive
        .entries()
        .iter()
        .map(|e| {
            let what = match &e.content {
                Content::File(data) => format!("file {}", String::from_utf8_lossy(data)),
                Content::Directory => String::from("dir"),
                Content::Symlink(target) => format!("-> {}", target),
            };
            (e.path.clone(), e.mode, what)
        })
        .collect())
}

fn finished(build: impl FnOnce(&mut Vec<u8>)) -> Vec<u8> {
    let mut out = Vec::new();
    build(&mut out);
    t::finish(&mut out);
    out
}

fn valid(c: &mut Checks) {
    let long = [b'n'; 150];
    let long_name = format!("src/{}", String::from_utf8_lossy(&long));
    let archive = finished(|o| {
        t::pax(o, b'g', &[(b"comment", b"0123abcd")]);
        t::dir(o, b"src/");
        t::file(o, b"src/a.c", 0o644, b"int x;\n");
        t::file(o, b"src/run", 0o755, b"#!/bin/sh\n");
        t::link(o, b"src/l", b'2', b"a.c");
        t::link(o, b"src/dangling", b'2', b"missing/x");
        t::link(o, b"src/h", b'1', b"src/run");
        let mut name = long_name.clone().into_bytes();
        name.push(0);
        t::long(o, b'L', &name);
        t::file(o, b"ignored", 0o600, b"long");
        t::pax(o, b'x', &[(b"path", "src/\u{e9}t\u{e9}".as_bytes()), (b"mtime", b"1.5"), (b"SCHILY.xattr.user.x", b"\0\xff")]);
        t::file(o, b"short", 0o644, b"pax");
        t::pax(o, b'x', &[(b"linkpath", b"run"), (b"hdrcharset", b"ISO-IR 10646 2000 UTF-8")]);
        t::link(o, b"src/pl", b'2', b"");
        t::entry(o, &H { name: b"tail", prefix: b"src", ..FILE }, b"");
        t::entry(o, &H { name: b"gnu", gnu: true, ..FILE }, b"");
        t::pax(o, b'x', &[(b"size", b"3")]);
        t::entry(o, &H { size: 0, ..h(b"src/sized", b'0', 0o640) }, b"abc");
    });
    let got = parse(&archive);
    let expected: Vec<(String, u32, String)> = vec![
        (String::from("gnu"), 0o644, String::from("file ")),
        (String::from("src"), 0o755, String::from("dir")),
        (String::from("src/a.c"), 0o644, String::from("file int x;\n")),
        (String::from("src/dangling"), 0o777, String::from("-> missing/x")),
        (String::from("src/h"), 0o755, String::from("file #!/bin/sh\n")),
        (String::from("src/l"), 0o777, String::from("-> a.c")),
        (long_name, 0o600, String::from("file long")),
        (String::from("src/pl"), 0o777, String::from("-> run")),
        (String::from("src/run"), 0o755, String::from("file #!/bin/sh\n")),
        (String::from("src/sized"), 0o640, String::from("file abc")),
        (String::from("src/tail"), 0o644, String::from("file ")),
        (String::from("src/\u{e9}t\u{e9}"), 0o644, String::from("file pax")),
    ];
    c.check(got.as_ref() == Ok(&expected), "tar: ustar, pax, GNU long names, links, prefix and pax size");
    c.check(parse(&finished(|_| {})) == Ok(Vec::new()), "tar: an archive of only the end marker is empty");
    let mut padded = archive.clone();
    padded.resize(padded.len() + 18 * BLOCK, 0);
    c.check(parse(&padded) == Ok(expected.clone()), "tar: zero blocks after the end marker");
    let gz = spam::gzip::encode(&archive);
    let plain = tar::decompress(&gz);
    c.check(plain.as_deref() == Ok(&archive[..]), "tar: gzip layer decodes");
    let mut gz_tail = gz.clone();
    gz_tail.extend_from_slice(&[1; 10]);
    c.check(
        tar::decompress(&gz_tail) == Err(Error::Compression(spam::gzip::Error::TrailingData)),
        "tar: gzip trailing data refused",
    );
    c.check(
        tar::decompress(&archive) == Err(Error::Compression(spam::gzip::Error::Header)),
        "tar: a plain tar is not gzip",
    );
    c.check(parse(&gz) == Err(Error::Truncated) || parse(&gz) == Err(Error::Checksum), "tar: gzip bytes are not a tar");
    let parsed = Archive::parse(&archive);
    if let Ok(a) = parsed {
        c.check(a.unpack_at(-1, "a/b", 0) == Err(Error::Destination), "tar: destination must be one name");
        c.check(a.unpack_at(-1, "x", u64::MAX) == Err(Error::Destination), "tar: time must fit a timestamp");
    }
}

fn header_cases(c: &mut Checks) {
    let good = finished(|o| t::file(o, b"f", 0o644, b"x"));
    let edit = |at: usize, value: &[u8], fix: bool| {
        let mut a = good.clone();
        a[at..at + value.len()].copy_from_slice(value);
        if fix {
            t::fix_checksum(&mut a[..BLOCK]);
        }
        a
    };
    let cases: Vec<(&str, Vec<u8>, Error)> = vec![
        ("empty input", Vec::new(), Error::Truncated),
        ("one zero block", vec![0; BLOCK], Error::Truncated),
        ("not whole blocks", good[..good.len() - 1].to_vec(), Error::Truncated),
        ("no end marker", good[..2 * BLOCK].to_vec(), Error::Truncated),
        ("half an end marker", good[..3 * BLOCK].to_vec(), Error::Truncated),
        ("bad checksum", edit(0, b"g", false), Error::Checksum),
        ("v7 header without magic", edit(257, &[0; 8], true), Error::Magic),
        ("ustar magic with GNU version", edit(263, b" \0", true), Error::Magic),
        ("mode with a leading space", edit(100, b" 000644\0", true), Error::Number),
        ("mode with a sign", edit(100, b"-000644\0", true), Error::Number),
        ("mode of NULs", edit(100, &[0; 8], true), Error::Number),
        ("mode digit 8", edit(100, b"0000648\0", true), Error::Number),
        ("base-256 size", edit(124, &[0x80, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1], true), Error::Number),
        ("size digits then garbage", edit(124, b"0000000001x\0", true), Error::Number),
        ("size beyond the limit", edit(124, b"77777777777\0", true), Error::Limit),
        ("size beyond the input", edit(124, b"00000010000\0", true), Error::Truncated),
        ("checksum with leading space", edit(148, b" 12345\0 ", false), Error::Number),
        ("trailing data", { let mut a = good.clone(); a.extend_from_slice(&[0; BLOCK - 1]); a.push(1); a }, Error::TrailingData),
        ("zero block then a header", { let mut a = vec![0; BLOCK]; a.extend_from_slice(&good); a }, Error::Truncated),
    ];
    for (what, input, expected) in cases {
        let got = parse(&input).map(|_| ());
        c.check(got == Err(expected), &format!("tar: {} gives {:?} (got {:?})", what, expected, got));
    }
    // A signed byte sum differs from the unsigned one when a byte is >= 0x80.
    let mut signed = finished(|o| t::file(o, "\u{e9}".as_bytes(), 0o644, b""));
    let sum: i64 = signed[..BLOCK]
        .iter()
        .enumerate()
        .map(|(i, &b)| if (148..156).contains(&i) { 32 } else { i64::from(b as i8) })
        .sum();
    signed[148..156].copy_from_slice(format!("{:06o}\0 ", sum).as_bytes());
    c.check(parse(&signed) == Err(Error::Checksum), "tar: a signed checksum is refused");
    for kind in *b"3467SVMDNAZX" {
        let a = finished(|o| t::entry(o, &h(b"dev", kind, 0o644), b""));
        c.check(parse(&a) == Err(Error::EntryType), &format!("tar: entry type {} refused", kind as char));
    }
}

fn entry_cases(c: &mut Checks) {
    type Build = fn(&mut Vec<u8>);
    let cases: &[(&str, Build, Error)] = &[
        ("absolute path", |o| t::file(o, b"/etc/x", 0o644, b""), Error::Path),
        ("dot-dot", |o| t::file(o, b"../x", 0o644, b""), Error::Path),
        ("inner dot-dot", |o| { t::dir(o, b"a/"); t::file(o, b"a/../../x", 0o644, b"") }, Error::Path),
        ("dot component", |o| t::file(o, b"./x", 0o644, b""), Error::Path),
        ("empty component", |o| { t::dir(o, b"a/"); t::file(o, b"a//x", 0o644, b"") }, Error::Path),
        ("empty name", |o| t::file(o, b"", 0o644, b""), Error::Path),
        ("only a slash", |o| t::dir(o, b"/"), Error::Path),
        ("control character", |o| t::file(o, b"a\nb", 0o644, b""), Error::Path),
        ("not UTF-8", |o| t::file(o, b"\xff", 0o644, b""), Error::Path),
        ("trailing slash on a file", |o| t::file(o, b"x/", 0o644, b""), Error::Path),
        ("two trailing slashes", |o| t::dir(o, b"x//"), Error::Path),
        ("set-user-ID", |o| t::file(o, b"x", 0o4755, b""), Error::Mode),
        ("set-group-ID directory", |o| t::entry(o, &h(b"d/", b'5', 0o2755), b""), Error::Mode),
        ("sticky", |o| t::entry(o, &h(b"d/", b'5', 0o1777), b""), Error::Mode),
        ("type bits in the mode", |o| t::file(o, b"x", 0o100644, b""), Error::Mode),
        ("directory with data", |o| t::entry(o, &H { size: 1, ..h(b"d/", b'5', 0o755) }, b"x"), Error::Size),
        ("symbolic link with data", |o| t::entry(o, &H { size: 1, link: b"a", ..h(b"l", b'2', 0o777) }, b"x"), Error::Size),
        ("absolute symbolic link", |o| t::link(o, b"l", b'2', b"/etc/passwd"), Error::Symlink),
        ("escaping symbolic link", |o| t::link(o, b"l", b'2', b"../outside"), Error::Symlink),
        ("deep escape", |o| { t::dir(o, b"a/"); t::link(o, b"a/l", b'2', b"../../x") }, Error::Symlink),
        ("escape through a link", |o| { t::link(o, b"a", b'2', b"."); t::link(o, b"b", b'2', b"a/../..") }, Error::Symlink),
        ("link loop", |o| t::link(o, b"a", b'2', b"a"), Error::Symlink),
        ("empty link target", |o| t::link(o, b"l", b'2', b""), Error::Symlink),
        ("link target with //", |o| t::link(o, b"l", b'2', b"a//b"), Error::Symlink),
        ("missing parent", |o| t::file(o, b"a/b", 0o644, b""), Error::Parent),
        ("parent is a file", |o| { t::file(o, b"a", 0o644, b""); t::file(o, b"a/b", 0o644, b"") }, Error::Parent),
        ("parent is a symbolic link", |o| { t::dir(o, b"d/"); t::link(o, b"l", b'2', b"d"); t::file(o, b"l/x", 0o644, b"") }, Error::Parent),
        ("duplicate file", |o| { t::file(o, b"x", 0o644, b"1"); t::file(o, b"x", 0o644, b"2") }, Error::Duplicate),
        ("duplicate directory", |o| { t::dir(o, b"d/"); t::dir(o, b"d") }, Error::Duplicate),
        ("file then directory", |o| { t::file(o, b"x", 0o644, b""); t::dir(o, b"x/") }, Error::Duplicate),
        ("hard link to nothing", |o| t::link(o, b"h", b'1', b"missing"), Error::HardLink),
        ("hard link to a later file", |o| { t::link(o, b"h", b'1', b"f"); t::file(o, b"f", 0o644, b"") }, Error::HardLink),
        ("hard link to a directory", |o| { t::dir(o, b"d/"); t::link(o, b"h", b'1', b"d") }, Error::HardLink),
        ("hard link to a symbolic link", |o| { t::link(o, b"l", b'2', b"x"); t::link(o, b"h", b'1', b"l") }, Error::HardLink),
        ("hard link out of the tree", |o| t::link(o, b"h", b'1', b"../etc/passwd"), Error::HardLink),
        ("hard link without target", |o| t::entry(o, &h(b"h", b'1', 0o644), b""), Error::HardLink),
        ("hard link with data", |o| { t::file(o, b"f", 0o644, b""); t::entry(o, &H { size: 1, link: b"f", ..h(b"h", b'1', 0o644) }, b"x") }, Error::Size),
        ("link name on a file", |o| t::entry(o, &H { name: b"f", link: b"x", ..FILE }, b""), Error::Meta),
        ("pax header then the end", |o| t::pax(o, b'x', &[(b"path", b"x")]), Error::Meta),
        ("two pax headers", |o| { t::pax(o, b'x', &[(b"path", b"x")]); t::pax(o, b'x', &[(b"path", b"y")]); t::file(o, b"f", 0o644, b"") }, Error::Meta),
        ("two long names", |o| { t::long(o, b'L', b"x\0"); t::long(o, b'L', b"y\0"); t::file(o, b"f", 0o644, b"") }, Error::Meta),
        ("pax path and long name", |o| { t::pax(o, b'x', &[(b"path", b"x")]); t::long(o, b'L', b"y\0"); t::file(o, b"f", 0o644, b"") }, Error::Meta),
        ("global header after a pax header", |o| { t::pax(o, b'x', &[(b"path", b"x")]); t::pax(o, b'g', &[(b"comment", b"c")]); t::file(o, b"f", 0o644, b"") }, Error::Meta),
        ("pax link path on a file", |o| { t::pax(o, b'x', &[(b"linkpath", b"x")]); t::file(o, b"f", 0o644, b"") }, Error::Meta),
        ("long name without NUL", |o| { t::long(o, b'L', b"x"); t::file(o, b"f", 0o644, b"") }, Error::LongName),
        ("long name with two NULs", |o| { t::long(o, b'L', b"x\0\0"); t::file(o, b"f", 0o644, b"") }, Error::LongName),
        ("empty long name", |o| { t::long(o, b'L', b"\0"); t::file(o, b"f", 0o644, b"") }, Error::LongName),
        ("long name not UTF-8", |o| { t::long(o, b'L', b"\xff\0"); t::file(o, b"f", 0o644, b"") }, Error::LongName),
        ("long name too long", |o| { t::long(o, b'L', &[b'a'; 4097]); t::file(o, b"f", 0o644, b"") }, Error::Limit),
        ("long name escapes", |o| { t::long(o, b'L', b"../x\0"); t::file(o, b"f", 0o644, b"") }, Error::Path),
        ("long link escapes", |o| { t::long(o, b'K', b"/etc\0"); t::link(o, b"l", b'2', b"x") }, Error::Symlink),
        ("pax path escapes", |o| { t::pax(o, b'x', &[(b"path", b"/x")]); t::file(o, b"f", 0o644, b"") }, Error::Path),
        ("pax size beyond input", |o| { t::pax(o, b'x', &[(b"size", b"99999")]); t::file(o, b"f", 0o644, b"") }, Error::Truncated),
        ("pax size beyond the limit", |o| { t::pax(o, b'x', &[(b"size", b"9999999999999")]); t::file(o, b"f", 0o644, b"") }, Error::Limit),
        ("pax header too large", |o| t::pax_raw(o, b'x', &[b'1'; 65537]), Error::Limit),
    ];
    for &(what, build, expected) in cases {
        let got = parse(&finished(build)).map(|_| ());
        c.check(got == Err(expected), &format!("tar: {} gives {:?} (got {:?})", what, expected, got));
    }
}

fn pax_cases(c: &mut Checks) {
    let records = tar_pax::records(b"12 path=abc\n12 k=v\nmore\n");
    c.check(
        records.as_ref().map(|r| r.len()) == Ok(2) && records.as_ref().map(|r| r[1].value) == Ok(&b"v\nmore"[..]),
        "pax: values may contain line feeds; lengths decide",
    );
    let cases: &[(&[u8], bool, Pax)] = &[
        (b"x", false, Pax::Length),
        (b"012 path=abc\n", false, Pax::Length),
        (b"013 path=abc\n", false, Pax::Length),
        (b"12 path=abc", false, Pax::Length),
        (b"11 path=abc\n", false, Pax::Length),
        (b"13 path=abc\n", false, Pax::Length),
        (b"1234567 k=v\n", false, Pax::Length),
        (b"12 path=abc\n\0\0\0", false, Pax::Length),
        (b"12path=abcd\n", false, Pax::Syntax),
        (b"11 pathabc\n", false, Pax::Syntax),
        (b"7 =abc\n", false, Pax::Syntax),
        (b"12 pa h=abc\n", false, Pax::Syntax),
        (b"12 path=abc\n12 path=def\n", false, Pax::Duplicate),
        (b"21 GNU.sparse.size=1\n", false, Pax::Key),
        (b"16 SCHILY.dev=1\n", false, Pax::Key),
        (b"18 hdrcharset=BIN\n", false, Pax::Key),
        (b"12 path=abc\n", true, Pax::Key),
        (b"16 linkpath=abc\n", true, Pax::Key),
        (b"9 size=1\n", true, Pax::Key),
        (b"8 path=\n", false, Pax::Value),
        (b"10 path=\0\n", false, Pax::Value),
        (b"10 path=\xff\n", false, Pax::Value),
        (b"10 size=x\n", false, Pax::Value),
        (b"11 size=01\n", false, Pax::Value),
        (b"11 size=-1\n", false, Pax::Value),
        (b"29 size=99999999999999999999\n", false, Pax::Value),
        (b"19 SCHILY.xattr.=1\n", false, Pax::Key),
    ];
    for (input, global, expected) in cases {
        let got = tar_pax::parse(input, *global);
        c.check(
            got == Err(*expected),
            &format!("pax: {:?} gives {:?} (got {:?})", String::from_utf8_lossy(input), expected, got),
        );
    }
    let ignored = tar_pax::parse(
        b"13 mtime=1.5\n10 uid=17\n12 uname=me\n15 comment=hi!\n25 SCHILY.xattr.user.a=\xff\n29 LIBARCHIVE.xattr.user.b=1\n",
        true,
    );
    c.check(ignored == Ok(tar_pax::Extended::default()), "pax: times, owners, comments and xattrs are ignored");
    let empty = tar_pax::parse(b"", false);
    c.check(empty == Ok(tar_pax::Extended::default()), "pax: an empty header has no records");
}

pub(super) fn run(c: &mut Checks) {
    valid(c);
    header_cases(c);
    entry_cases(c);
    pax_cases(c);
}
