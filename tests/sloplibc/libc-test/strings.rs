//! Tests for the byte-string helpers of `sloplibc::bytes` (search, tokens), for the
//! `strlen` that sloplibc provides to the compiler, for the ordering of byte slices
//! (which goes through sloplibc's `memcmp`) and for the error texts of `Errno`.

use alloc::format;
use alloc::vec::Vec;
use core::cmp::Ordering;

use sloplibc::bytes::{find, next_token, tokens, Lossy};
use sloplibc::errno::Errno;
use sloplibc::mem::strlen;

use crate::harness::expect;

/// Where `part` starts inside `whole`, if it is a subslice of it.
fn offset_in(whole: &[u8], part: &[u8]) -> Option<usize> {
    let start = (part.as_ptr() as usize).checked_sub(whole.as_ptr() as usize)?;
    if start + part.len() <= whole.len() {
        Some(start)
    } else {
        None
    }
}

/// A token with the given contents at the given offset of `whole`.
fn is_token(token: Option<&[u8]>, whole: &[u8], at: usize, want: &[u8]) -> bool {
    token.is_some_and(|t| t == want && offset_in(whole, t) == Some(at))
}

fn test_next_token() {
    let s1: &[u8] = b"a,b,,c";
    let mut rest = s1;
    expect(is_token(next_token(&mut rest, b","), s1, 0, b"a"), "next_token first token");
    expect(rest == b"b,,c", "next_token leaves the input behind the delimiter");
    expect(is_token(next_token(&mut rest, b","), s1, 2, b"b"), "next_token second token");
    expect(rest == b",c", "next_token consumes one delimiter after a token");
    expect(is_token(next_token(&mut rest, b","), s1, 5, b"c"), "next_token skips empty fields");
    expect(rest.is_empty(), "next_token leaves nothing after the last token");
    expect(next_token(&mut rest, b",").is_none(), "next_token returns None at the end");
    expect(next_token(&mut rest, b",").is_none(), "next_token keeps returning None after the end");
    expect(s1 == b"a,b,,c", "next_token does not change the input");

    let mut rest: &[u8] = b",,lead and trail;;";
    expect(next_token(&mut rest, b",; ") == Some(b"lead"), "next_token skips leading delimiters");
    expect(next_token(&mut rest, b",; ") == Some(b"and"), "next_token with several delimiter bytes");
    expect(
        next_token(&mut rest, b",; ") == Some(b"trail"),
        "next_token token before trailing delimiters",
    );
    expect(next_token(&mut rest, b",; ").is_none(), "next_token ignores trailing delimiters");

    let mut rest: &[u8] = b",,,";
    expect(next_token(&mut rest, b",").is_none(), "next_token of only delimiters is None");
    expect(rest.is_empty(), "next_token of only delimiters consumes them");
    expect(next_token(&mut rest, b",").is_none(), "next_token stays at the end after only delimiters");
    let mut rest: &[u8] = b"";
    expect(next_token(&mut rest, b",").is_none(), "next_token of an empty string is None");

    let s5: &[u8] = b"one two";
    let mut rest = s5;
    expect(
        is_token(next_token(&mut rest, b","), s5, 0, b"one two"),
        "next_token without a delimiter returns the whole string",
    );
    expect(next_token(&mut rest, b",").is_none(), "next_token single token then None");

    let mut rest = s5;
    expect(
        is_token(next_token(&mut rest, b""), s5, 0, b"one two"),
        "next_token with an empty delimiter set returns the string",
    );
    let mut rest: &[u8] = b"";
    expect(
        next_token(&mut rest, b"").is_none(),
        "next_token of an empty string with an empty delimiter set is None",
    );

    // The delimiter set may change between calls.
    let mut rest: &[u8] = b"k=v;x";
    expect(next_token(&mut rest, b"=") == Some(b"k"), "next_token first delimiter set");
    expect(next_token(&mut rest, b";") == Some(b"v"), "next_token changed delimiter set");
    expect(next_token(&mut rest, b";") == Some(b"x"), "next_token last token after a set change");
    expect(next_token(&mut rest, b";").is_none(), "next_token end after a set change");

    // What follows the first token can be taken as it is.
    let mut rest: &[u8] = b"  say  hello, world ";
    expect(
        next_token(&mut rest, b" ") == Some(b"say") && rest == b" hello, world ",
        "next_token leaves the remainder untouched",
    );

    // A NUL is a byte like any other: part of a token, or a delimiter.
    let mut rest: &[u8] = b"a\0b c";
    expect(next_token(&mut rest, b" ") == Some(b"a\0b"), "next_token keeps a NUL inside a token");
    let mut rest: &[u8] = b"a\0b";
    expect(
        next_token(&mut rest, b"\0") == Some(b"a") && rest == b"b",
        "next_token splits at a NUL delimiter",
    );
    let mut rest: &[u8] = b"\xff\x80,\xfe";
    expect(
        next_token(&mut rest, b",") == Some(b"\xff\x80") && next_token(&mut rest, b",") == Some(b"\xfe"),
        "next_token handles high-bit bytes",
    );
    let mut rest: &[u8] = b"a\xffb";
    expect(
        next_token(&mut rest, b"\xff") == Some(b"a") && rest == b"b",
        "next_token splits at a high-bit delimiter",
    );
}

/// Two token streams in use at once do not disturb each other.
fn test_interleaved() {
    let mut rest_a: &[u8] = b"a,b,c";
    let mut rest_b: &[u8] = b"1;2";

    expect(next_token(&mut rest_a, b",") == Some(b"a"), "interleaved: first token");
    expect(next_token(&mut rest_b, b";") == Some(b"1"), "interleaved: a second state");
    expect(next_token(&mut rest_a, b",") == Some(b"b"), "interleaved: resumes the first string");
    expect(next_token(&mut rest_b, b";") == Some(b"2"), "interleaved: resumes the second string");
    expect(next_token(&mut rest_a, b",") == Some(b"c"), "interleaved: last token");
    expect(next_token(&mut rest_a, b",").is_none(), "interleaved: reaches the end");
    expect(next_token(&mut rest_b, b";").is_none(), "interleaved: second state reaches the end");
}

fn test_tokens() {
    let got: Vec<&[u8]> = tokens(b"a,b,,c", b",").collect();
    expect(got == [b"a", b"b", b"c"], "tokens yields the non-empty fields");

    let got: Vec<&[u8]> = tokens(b",,lead and trail;;", b",; ").collect();
    expect(
        got == [b"lead".as_slice(), b"and", b"trail"],
        "tokens ignores leading and trailing delimiters",
    );

    expect(tokens(b",,,", b",").next().is_none(), "tokens of only delimiters is empty");
    expect(tokens(b"", b",").next().is_none(), "tokens of an empty string is empty");
    expect(tokens(b"", b"").next().is_none(), "tokens of nothing by nothing is empty");

    let got: Vec<&[u8]> = tokens(b"one two", b"").collect();
    expect(got == [b"one two"], "tokens with an empty delimiter set yields the string");

    let mut it = tokens(b"start svc  with args", b" \t");
    expect(it.rest() == b"start svc  with args", "Tokens::rest starts as the whole input");
    expect(it.next() == Some(b"start"), "tokens first token");
    expect(it.next() == Some(b"svc"), "tokens second token");
    expect(it.rest() == b" with args", "Tokens::rest is the input behind the last delimiter");
    expect(it.clone().count() == 2, "a cloned Tokens continues independently");
    expect(it.next() == Some(b"with") && it.next() == Some(b"args"), "tokens remaining tokens");
    expect(it.next().is_none() && it.next().is_none(), "tokens stays finished");
    expect(it.rest().is_empty(), "Tokens::rest is empty at the end");
}

fn test_find() {
    let h: &[u8] = b"hello world";

    expect(find(h, b"") == Some(0), "find with an empty needle matches at the start");
    expect(find(b"", b"") == Some(0), "find of two empty strings matches");
    expect(find(b"", b"a").is_none(), "find in an empty haystack");
    expect(find(h, b"hello") == Some(0), "find finds a match at the start");
    expect(find(h, b"o w") == Some(4), "find finds a match in the middle");
    expect(find(h, b"world") == Some(6), "find finds a match at the end");
    expect(find(h, b"hello world") == Some(0), "find matches the whole haystack");
    expect(find(h, b"worlds").is_none(), "find: needle running past the end");
    expect(find(h, b"xyz").is_none(), "find returns None when absent");
    expect(find(h, b"hello world!").is_none(), "find: needle longer than haystack");
    expect(find(b"aaab", b"aab") == Some(1), "find retries after a partial match");
    expect(find(b"abcabd", b"abd") == Some(3), "find finds the second candidate");
    expect(find(h, b"o") == Some(4), "find returns the first of several matches");
    expect(find(h, b"d") == Some(10), "find matches a single last byte");
    expect(find(b"a\0b\0c", b"\0c") == Some(3), "find treats NUL as a byte");
    expect(find(b"x\xff\x80y", b"\xff\x80") == Some(1), "find matches high-bit bytes");
    expect(find(b"ab", b"abc").is_none(), "find: needle one byte longer than haystack");
}

/// `strlen` of a NUL-terminated buffer.
fn c_len(s: &[u8]) -> usize {
    // A missing terminator would be a mistake in the test itself; report it instead
    // of reading past the buffer.
    if !s.contains(&0) {
        return usize::MAX;
    }
    // SAFETY: the buffer holds a NUL, so the scan ends inside it.
    unsafe { strlen(s.as_ptr().cast()) }
}

fn test_strlen() {
    expect(c_len(b"\0") == 0, "strlen of an empty string is 0");
    expect(c_len(b"a\0") == 1, "strlen of one byte");
    expect(c_len(b"hello\0") == 5, "strlen of hello");
    expect(c_len(b"ab\0cd\0") == 2, "strlen stops at the first NUL");
    expect(c_len(b"\xff\x80\0") == 2, "strlen counts high-bit bytes");

    let mut big = [b'x'; 1001];
    big[1000] = 0;
    expect(c_len(&big) == 1000, "strlen of a 1000-byte string");
}

/// Byte strings order as `strcmp` ordered them: byte by byte as unsigned values, a
/// prefix before the longer string. The comparison of `[u8]` is `core`'s, on top of
/// the `memcmp` in sloplibc.
fn test_ordering() {
    // Through a non-inlined call, so that the comparison happens at run time.
    #[inline(never)]
    fn cmp(a: &[u8], b: &[u8]) -> Ordering {
        core::hint::black_box(a).cmp(core::hint::black_box(b))
    }

    expect(cmp(b"", b"") == Ordering::Equal, "two empty byte strings are equal");
    expect(cmp(b"abc", b"abc") == Ordering::Equal, "equal byte strings are equal");
    expect(cmp(b"abc", b"abd") == Ordering::Less, "a smaller byte orders first");
    expect(cmp(b"abd", b"abc") == Ordering::Greater, "a larger byte orders last");
    expect(cmp(b"ab", b"abc") == Ordering::Less, "a prefix orders first");
    expect(cmp(b"abc", b"ab") == Ordering::Greater, "a longer string orders after its prefix");
    expect(cmp(b"", b"a") == Ordering::Less, "the empty string orders first");
    expect(cmp(b"\x80", b"a") == Ordering::Greater, "bytes compare as unsigned values");
    expect(cmp(b"a", b"\xff") == Ordering::Less, "0xff sorts after ASCII");
    expect(cmp(b"abcX", b"abcY") == Ordering::Less, "the last byte is compared");
    expect(cmp(b"a\0x", b"a\0y") == Ordering::Less, "bytes after a NUL are compared");
    expect(
        core::hint::black_box(b"abcX".as_slice())[..3] == core::hint::black_box(b"abcY".as_slice())[..3],
        "equality stops at the slice length",
    );
}

fn test_errno_text() {
    expect(
        format!("{}", Errno::ENOENT) == "No such file or directory",
        "Errno describes ENOENT",
    );
    expect(
        format!("{}", Errno::ENOTTY) == "Inappropriate ioctl for device",
        "Errno describes ENOTTY",
    );
    expect(format!("{}", Errno(999999)) == "999999", "Errno describes an unknown error");
    expect(format!("{}", Errno(-5)) == "-5", "Errno describes a negative unknown error");
    expect(format!("{}", Errno(0)) == "Success", "Errno describes success");
    expect(
        Errno::ENOENT.description() == Some("No such file or directory")
            && Errno(999999).description().is_none(),
        "Errno::description gives the text or None",
    );
}

fn test_lossy() {
    expect(format!("{}", Lossy(b"plain")) == "plain", "Lossy shows ASCII as it is");
    expect(
        format!("{}", Lossy("caf\u{e9}".as_bytes())) == "caf\u{e9}",
        "Lossy shows valid UTF-8 as it is",
    );
    expect(
        format!("[{}]", Lossy(b"a\xffb\xc3")) == "[a\u{fffd}b\u{fffd}]",
        "Lossy shows each invalid sequence as U+FFFD",
    );
    expect(format!("{}", Lossy(b"")).is_empty(), "Lossy of an empty string is empty");
}

pub fn run() {
    test_next_token();
    test_interleaved();
    test_tokens();
    test_find();
    test_strlen();
    test_ordering();
    test_errno_text();
    test_lossy();
}
