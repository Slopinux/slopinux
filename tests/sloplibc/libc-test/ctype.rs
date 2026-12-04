//! Tests for `sloplibc::ctype`.
//!
//! Every function is checked for every byte against a reference written differently
//! from the implementation: explicit character lists from C17 7.4.1 / the POSIX
//! locale definition instead of code ranges (D-014).

use sloplibc::ctype;

use crate::harness::expect;

const UPPER: &[u8] = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ";
const LOWER: &[u8] = b"abcdefghijklmnopqrstuvwxyz";
const DIGIT: &[u8] = b"0123456789";
const XDIGIT: &[u8] = b"0123456789abcdefABCDEF";
const PUNCT: &[u8] = b"!\"#$%&'()*+,-./:;<=>?@[\\]^_`{|}~";
const SPACE: &[u8] = b" \t\n\x0b\x0c\r";
const BLANK: &[u8] = b" \t";

fn in_list(c: u8, list: &[u8]) -> bool {
    list.contains(&c)
}

fn ref_cntrl(c: u8) -> bool {
    c < 32 || c == 127
}

fn ref_alpha(c: u8) -> bool {
    in_list(c, UPPER) || in_list(c, LOWER)
}

fn ref_alnum(c: u8) -> bool {
    ref_alpha(c) || in_list(c, DIGIT)
}

fn ref_graph(c: u8) -> bool {
    ref_alnum(c) || in_list(c, PUNCT)
}

fn ref_print(c: u8) -> bool {
    ref_graph(c) || c == b' '
}

/// The byte at the same place in `to` as `c` has in `from`, or `c` itself.
fn ref_map(c: u8, from: &[u8], to: &[u8]) -> u8 {
    match from.iter().position(|&x| x == c) {
        Some(i) => to[i],
        None => c,
    }
}

fn check_all_bytes() {
    let mut ok = [true; 14];

    for c in 0..=255u8 {
        ok[0] &= ctype::is_alnum(c) == ref_alnum(c);
        ok[1] &= ctype::is_alpha(c) == ref_alpha(c);
        ok[2] &= ctype::is_blank(c) == in_list(c, BLANK);
        ok[3] &= ctype::is_cntrl(c) == ref_cntrl(c);
        ok[4] &= ctype::is_digit(c) == in_list(c, DIGIT);
        ok[5] &= ctype::is_graph(c) == ref_graph(c);
        ok[6] &= ctype::is_lower(c) == in_list(c, LOWER);
        ok[7] &= ctype::is_print(c) == ref_print(c);
        ok[8] &= ctype::is_punct(c) == in_list(c, PUNCT);
        ok[9] &= ctype::is_space(c) == in_list(c, SPACE);
        ok[10] &= ctype::is_upper(c) == in_list(c, UPPER);
        ok[11] &= ctype::is_xdigit(c) == in_list(c, XDIGIT);
        ok[12] &= ctype::to_lower(c) == ref_map(c, UPPER, LOWER);
        ok[13] &= ctype::to_upper(c) == ref_map(c, LOWER, UPPER);
    }

    expect(ok[0], "is_alnum matches the reference for 0..=255");
    expect(ok[1], "is_alpha matches the reference for 0..=255");
    expect(ok[2], "is_blank matches the reference for 0..=255");
    expect(ok[3], "is_cntrl matches the reference for 0..=255");
    expect(ok[4], "is_digit matches the reference for 0..=255");
    expect(ok[5], "is_graph matches the reference for 0..=255");
    expect(ok[6], "is_lower matches the reference for 0..=255");
    expect(ok[7], "is_print matches the reference for 0..=255");
    expect(ok[8], "is_punct matches the reference for 0..=255");
    expect(ok[9], "is_space matches the reference for 0..=255");
    expect(ok[10], "is_upper matches the reference for 0..=255");
    expect(ok[11], "is_xdigit matches the reference for 0..=255");
    expect(ok[12], "to_lower matches the reference for 0..=255");
    expect(ok[13], "to_upper matches the reference for 0..=255");
}

/// Sanity checks on the reference itself, so a broken list cannot pass silently.
fn check_reference() {
    let count = |class: &dyn Fn(u8) -> bool| (0..=255u8).filter(|&c| class(c)).count();

    expect(count(&ref_print) == 95, "reference: 95 printable characters");
    expect(count(&ref_cntrl) == 33, "reference: 33 control characters");
    expect(count(&|c| in_list(c, PUNCT)) == 32, "reference: 32 punctuation characters");
    expect(count(&|c| in_list(c, SPACE)) == 6, "reference: 6 space characters");
}

/// Bytes with the high bit set belong to no class and are not case mapped, whatever
/// they would mean in Latin-1 or as part of a UTF-8 sequence.
fn check_high_bytes() {
    let mut ok = true;

    for c in 128..=255u8 {
        ok &= !(ctype::is_alnum(c)
            || ctype::is_alpha(c)
            || ctype::is_blank(c)
            || ctype::is_cntrl(c)
            || ctype::is_digit(c)
            || ctype::is_graph(c)
            || ctype::is_lower(c)
            || ctype::is_print(c)
            || ctype::is_punct(c)
            || ctype::is_space(c)
            || ctype::is_upper(c)
            || ctype::is_xdigit(c));
        ok &= ctype::to_lower(c) == c && ctype::to_upper(c) == c;
    }
    expect(ok, "bytes 128..=255 are unclassified and unmapped");
}

pub fn run() {
    check_reference();
    check_all_bytes();
    check_high_bytes();
    // The classes are usable in constant expressions.
    const Q_IS_ALPHA: bool = ctype::is_alpha(b'q') && ctype::is_digit(b'7');
    expect(Q_IS_ALPHA, "the classification functions are const");
}
