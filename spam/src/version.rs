//! Package versions and version constraints (SPAM specification §5 and §9; the
//! rules are in docs/spam/README.md).
//!
//! A version is either a Semantic Version 2.0.0 (`1.2.3`, `1.0.0-rc.1+build.5`) or,
//! for software that does not follow SemVer, a *generic* version (`2024.1`, `9.6p1`,
//! `1.2.3.4`). Two SemVer versions compare by SemVer precedence. Any other pair
//! compares segment by segment, with the convention of Debian and RPM: the text is
//! split at `.`, `-`, `+` and `_` and between digits and letters, and `~` starts a
//! pre-release. Numbers compare numerically, letters bytewise, and the order of kinds
//! is `~` < end of version < letters < number, so
//! `1.0~rc1 < 1.0 < 1.0a < 1.0.1` and `9.6 < 9.6p1 < 9.7`. A SemVer version takes
//! part in that order as its three numbers, then `~` and its pre-release identifiers
//! if it has any (build metadata ignored; non-numeric identifiers rank above numbers
//! as SemVer requires), so one order covers both kinds.
//! Versions of equal precedence that are spelled differently (`1.0.0+a`, `1.0.0+b`)
//! are ordered by their text, so the order is total and agrees with equality.
//!
//! A constraint is `*` or comparators joined by `,`, all of which must hold:
//! `1.2` (prefix: the 1.2 series), `=1.2.3` (exactly that version), `>V`, `>=V`,
//! `<V`, `<=V`, `^V`, `~V` (the last two only for SemVer versions).
//!
//! Text that starts like SemVer with a pre-release or build part (`1.0.0-...`) must
//! be valid SemVer; it is never reinterpreted as a generic version.

use alloc::string::String;
use alloc::vec::Vec;
use core::cmp::Ordering;
use core::fmt;

/// Longer version or constraint text is an error.
pub const MAX_LENGTH: usize = 128;
/// A constraint may join at most this many comparators.
pub const MAX_COMPARATORS: usize = 16;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum VersionError {
    Empty,
    TooLong,
    /// Only ASCII letters, digits and `.`, `-`, `+`, `_`, `~` are allowed.
    BadCharacter(char),
    /// A version starts with a letter or digit.
    BadStart,
    /// Empty segment: two separators in a row, or one at the end.
    EmptySegment,
    /// Starts like SemVer (`N.N.N-` or `N.N.N+`) but is not valid SemVer: rejected
    /// rather than read as a generic version, where `1.0.0-rc_1` would sort after
    /// `1.0.0` (review of #77). The fault is the leftmost cause (#80).
    BadSemver(SemverFault),
}

/// Why text that starts like SemVer is not valid SemVer.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum SemverFault {
    /// A leading zero in MAJOR, MINOR or PATCH (`2024.01.15-1`, `1.02.3-rc`).
    CoreLeadingZero,
    /// A leading zero in a numeric pre-release identifier (`1.0.0-01`).
    PreLeadingZero,
    /// A number in the version or a numeric pre-release identifier beyond 64 bits.
    TooLarge,
    /// A pre-release or build identifier with a character other than a letter, digit
    /// or `-` (`1.0.0-rc_1`, `1.0.0+b~1`).
    BadIdentifier,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ReqError {
    Empty,
    TooLong,
    TooManyComparators,
    EmptyComparator,
    BadVersion(VersionError),
    /// `^` and `~` need a SemVer version (or a prefix of one).
    NeedsSemver,
}

impl fmt::Display for VersionError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            VersionError::Empty => f.write_str("empty version"),
            VersionError::TooLong => write!(f, "version longer than {} characters", MAX_LENGTH),
            VersionError::BadCharacter(c) if c.is_ascii_graphic() => {
                write!(f, "character '{}' not allowed in a version", c)
            }
            VersionError::BadCharacter(c) => {
                write!(f, "character U+{:04X} not allowed in a version", *c as u32)
            }
            VersionError::BadStart => f.write_str("a version starts with a letter or digit"),
            VersionError::EmptySegment => f.write_str("empty part in a version"),
            VersionError::BadSemver(fault) => write!(f, "{}", fault),
        }
    }
}

impl fmt::Display for SemverFault {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(match self {
            SemverFault::CoreLeadingZero => {
                "leading zero in a semantic version number (for 2024.01.15-1 write 2024.1.15-1, or use a fourth part: 2024.01.15.1)"
            }
            SemverFault::PreLeadingZero => {
                "leading zero in a numeric pre-release identifier (1.0.0-1, not 1.0.0-01)"
            }
            SemverFault::TooLarge => "number in a semantic version does not fit in 64 bits",
            SemverFault::BadIdentifier => {
                "looks like a semantic version but is not one (pre-release and build identifiers are letters, digits and '-')"
            }
        })
    }
}

impl fmt::Display for ReqError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            ReqError::Empty => f.write_str("empty version constraint"),
            ReqError::TooLong => write!(f, "constraint longer than {} characters", MAX_LENGTH),
            ReqError::TooManyComparators => {
                write!(f, "more than {} comparators in a constraint", MAX_COMPARATORS)
            }
            ReqError::EmptyComparator => f.write_str("empty comparator in a constraint"),
            ReqError::BadVersion(e) => write!(f, "{}", e),
            ReqError::NeedsSemver => f.write_str("'^' and '~' need a semantic version"),
        }
    }
}

// ------------------------------------------------------------------------ pieces

/// A SemVer pre-release identifier.
#[derive(Clone, Debug, PartialEq, Eq)]
enum Ident {
    Number(u64),
    Text(String),
}

impl Ord for Ident {
    fn cmp(&self, other: &Ident) -> Ordering {
        match (self, other) {
            (Ident::Number(a), Ident::Number(b)) => a.cmp(b),
            (Ident::Text(a), Ident::Text(b)) => a.as_bytes().cmp(b.as_bytes()),
            (Ident::Number(_), Ident::Text(_)) => Ordering::Less,
            (Ident::Text(_), Ident::Number(_)) => Ordering::Greater,
        }
    }
}

impl PartialOrd for Ident {
    fn partial_cmp(&self, other: &Ident) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}

/// A SemVer version, or a prefix of one in a constraint (`parts` is 1 to 3).
#[derive(Clone, Debug, PartialEq, Eq)]
struct Semver {
    numbers: [u64; 3],
    parts: usize,
    pre: Vec<Ident>,
}

/// One element of the order every version is compared in: digits (leading zeros
/// removed), letters, the `~` that starts a pre-release, or a SemVer pre-release
/// identifier that is not a number.
#[derive(Clone, Debug, PartialEq, Eq)]
enum Segment {
    Tilde,
    Number(String),
    Text(String),
    /// Only SemVer versions have these; ranking them above numbers gives SemVer's
    /// "numeric identifiers have lower precedence than alphanumeric ones".
    PreText(String),
}

/// The order of one element (`None` is the end of the version):
/// `~` < end < text < number < SemVer pre-release text. One total order of elements,
/// compared lexicographically, keeps the order of versions total and transitive even
/// between SemVer and generic versions.
fn segment_cmp(a: Option<&Segment>, b: Option<&Segment>) -> Ordering {
    fn rank(s: Option<&Segment>) -> u8 {
        match s {
            Some(Segment::Tilde) => 0,
            None => 1,
            Some(Segment::Text(_)) => 2,
            Some(Segment::Number(_)) => 3,
            Some(Segment::PreText(_)) => 4,
        }
    }
    match (a, b) {
        (Some(Segment::Number(x)), Some(Segment::Number(y))) => {
            x.len().cmp(&y.len()).then_with(|| x.as_bytes().cmp(y.as_bytes()))
        }
        (Some(Segment::Text(x)), Some(Segment::Text(y)))
        | (Some(Segment::PreText(x)), Some(Segment::PreText(y))) => x.as_bytes().cmp(y.as_bytes()),
        _ => rank(a).cmp(&rank(b)),
    }
}

/// The segments before the first `~`.
fn release_part(segments: &[Segment]) -> &[Segment] {
    let end = segments.iter().position(|s| *s == Segment::Tilde).unwrap_or(segments.len());
    &segments[..end]
}

/// Compares the first `limit` elements (all, with `None`) of two segment lists.
fn segments_cmp(a: &[Segment], b: &[Segment], limit: Option<usize>) -> Ordering {
    let length = limit.unwrap_or(a.len().max(b.len()));
    for i in 0..length {
        let order = segment_cmp(a.get(i), b.get(i));
        if order != Ordering::Equal || (a.get(i).is_none() && b.get(i).is_none()) {
            return order;
        }
    }
    Ordering::Equal
}

fn is_separator(c: char) -> bool {
    matches!(c, '.' | '-' | '+' | '_' | '~')
}

fn check_text(text: &str) -> Result<(), VersionError> {
    if text.is_empty() {
        return Err(VersionError::Empty);
    }
    if text.len() > MAX_LENGTH {
        return Err(VersionError::TooLong);
    }
    if let Some(c) = text.chars().find(|c| !c.is_ascii_alphanumeric() && !is_separator(*c)) {
        return Err(VersionError::BadCharacter(c));
    }
    if !text.starts_with(|c: char| c.is_ascii_alphanumeric()) {
        return Err(VersionError::BadStart);
    }
    if text.ends_with(is_separator) || text.as_bytes().windows(2).any(|w| {
        is_separator(w[0] as char) && is_separator(w[1] as char)
    }) {
        return Err(VersionError::EmptySegment);
    }
    Ok(())
}

fn segments(text: &str) -> Vec<Segment> {
    let mut out = Vec::new();
    let mut current = String::new();
    let mut digits = false;
    let flush = |current: &mut String, digits: bool, out: &mut Vec<Segment>| {
        if current.is_empty() {
            return;
        }
        if digits {
            let trimmed = current.trim_start_matches('0');
            out.push(Segment::Number(String::from(if trimmed.is_empty() { "0" } else { trimmed })));
        } else {
            out.push(Segment::Text(current.clone()));
        }
        current.clear();
    };
    for c in text.chars() {
        if is_separator(c) {
            flush(&mut current, digits, &mut out);
            if c == '~' {
                out.push(Segment::Tilde);
            }
            continue;
        }
        let is_digit = c.is_ascii_digit();
        if !current.is_empty() && is_digit != digits {
            flush(&mut current, digits, &mut out);
        }
        digits = is_digit;
        current.push(c);
    }
    flush(&mut current, digits, &mut out);
    out
}

/// A SemVer numeric identifier: digits, no leading zero, fits in 64 bits.
fn semver_number(text: &str) -> Option<u64> {
    let valid = !text.is_empty()
        && text.bytes().all(|b| b.is_ascii_digit())
        && !(text.len() > 1 && text.starts_with('0'));
    if valid {
        text.parse().ok()
    } else {
        None
    }
}

fn semver_identifiers(text: &str, numeric_rules: bool) -> Option<Vec<Ident>> {
    let mut out = Vec::new();
    for part in text.split('.') {
        if part.is_empty() || !part.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-') {
            return None;
        }
        if part.bytes().all(|b| b.is_ascii_digit()) {
            if numeric_rules {
                out.push(Ident::Number(semver_number(part)?));
            }
        } else if numeric_rules {
            out.push(Ident::Text(String::from(part)));
        }
    }
    Some(out)
}

/// SemVer 2.0.0 syntax; with `partial`, also `MAJOR` and `MAJOR.MINOR`.
fn parse_semver(text: &str, partial: bool) -> Option<Semver> {
    let (rest, build) = match text.split_once('+') {
        Some((rest, build)) => (rest, Some(build)),
        None => (text, None),
    };
    if let Some(build) = build {
        semver_identifiers(build, false)?;
    }
    let (core, pre) = match rest.split_once('-') {
        Some((core, pre)) => (core, semver_identifiers(pre, true)?),
        None => (rest, Vec::new()),
    };
    let mut numbers = [0u64; 3];
    let mut parts = 0;
    for part in core.split('.') {
        if parts == 3 {
            return None;
        }
        numbers[parts] = semver_number(part)?;
        parts += 1;
    }
    let complete = parts == 3;
    if !complete && (!partial || !pre.is_empty() || build.is_some()) {
        return None;
    }
    Some(Semver { numbers, parts, pre })
}

/// True for text that starts like a SemVer version with a pre-release or build part:
/// three dot-separated runs of digits, then `-` or `+`.
fn looks_like_semver(text: &str) -> bool {
    let Some(end) = text.find(['-', '+']) else { return false };
    let core: Vec<&str> = text[..end].split('.').collect();
    core.len() == 3 && core.iter().all(|p| !p.is_empty() && p.bytes().all(|b| b.is_ascii_digit()))
}

/// Why `text`, for which `looks_like_semver` holds and `parse_semver` failed, is not
/// SemVer: the first fault from the left. Checks the same rules as `parse_semver`.
fn semver_fault(text: &str) -> SemverFault {
    let number = |part: &str, leading_zero: SemverFault| {
        if part.len() > 1 && part.starts_with('0') {
            Some(leading_zero)
        } else if part.parse::<u64>().is_err() {
            Some(SemverFault::TooLarge)
        } else {
            None
        }
    };
    let identifiers = |part: Option<&str>, numeric_rules: bool| {
        part?.split('.').find_map(|ident| {
            if !ident.bytes().all(|b| b.is_ascii_alphanumeric() || b == b'-') {
                Some(SemverFault::BadIdentifier)
            } else if numeric_rules && ident.bytes().all(|b| b.is_ascii_digit()) {
                number(ident, SemverFault::PreLeadingZero)
            } else {
                None
            }
        })
    };
    let (rest, build) = text.split_once('+').map_or((text, None), |(r, b)| (r, Some(b)));
    let (core, pre) = rest.split_once('-').map_or((rest, None), |(c, p)| (c, Some(p)));
    core.split('.')
        .find_map(|part| number(part, SemverFault::CoreLeadingZero))
        .or_else(|| identifiers(pre, true))
        .or_else(|| identifiers(build, false))
        // Not reached: every way `parse_semver` fails on such text is one of the above
        // (empty identifiers are rejected earlier by `check_text`).
        .unwrap_or(SemverFault::BadIdentifier)
}

/// SemVer precedence of `a` against the first `b.parts` numbers of `b`; pre-releases
/// count only when `b` is complete.
fn semver_cmp(a: &Semver, b: &Semver) -> Ordering {
    for i in 0..b.parts {
        let order = a.numbers[i].cmp(&b.numbers[i]);
        if order != Ordering::Equal {
            return order;
        }
    }
    if b.parts < 3 {
        return Ordering::Equal;
    }
    match (a.pre.is_empty(), b.pre.is_empty()) {
        (true, true) => Ordering::Equal,
        (true, false) => Ordering::Greater,
        (false, true) => Ordering::Less,
        (false, false) => a.pre.cmp(&b.pre),
    }
}

// ----------------------------------------------------------------------- Version

/// A package version: its exact text and how it orders.
#[derive(Clone, Debug)]
pub struct Version {
    text: String,
    semver: Option<Semver>,
    segments: Vec<Segment>,
}

impl Version {
    pub fn parse(text: &str) -> Result<Version, VersionError> {
        check_text(text)?;
        let semver = parse_semver(text, false);
        if semver.is_none() && looks_like_semver(text) {
            return Err(VersionError::BadSemver(semver_fault(text)));
        }
        let segments = match &semver {
            Some(s) => semver_segments(s),
            None => segments(text),
        };
        Ok(Version { text: String::from(text), semver, segments })
    }

    /// The version exactly as written.
    pub fn as_str(&self) -> &str {
        &self.text
    }

    pub fn is_semver(&self) -> bool {
        self.semver.is_some()
    }

    /// Major, minor and patch of a SemVer version; None for a generic version.
    pub fn semver_numbers(&self) -> Option<[u64; 3]> {
        self.semver.as_ref().map(|s| s.numbers)
    }

    /// True for a pre-release: a SemVer pre-release (`1.0.0-rc.1`) or a generic version
    /// with `~` (`2.0~rc1`); both sort before the release they lead up to.
    pub fn is_prerelease(&self) -> bool {
        self.segments.contains(&Segment::Tilde)
    }

    /// The segments before the pre-release part (all of them for a release).
    fn release_part(&self) -> &[Segment] {
        release_part(&self.segments)
    }

    /// The order of precedence: SemVer precedence between two SemVer versions (build
    /// metadata ignored), the generic order otherwise; both come from the same
    /// element order. `Equal` for different spellings of the same version.
    pub fn precedence(&self, other: &Version) -> Ordering {
        segments_cmp(&self.segments, &other.segments, None)
    }
}

impl PartialEq for Version {
    fn eq(&self, other: &Version) -> bool {
        self.text == other.text
    }
}

impl Eq for Version {}

impl Ord for Version {
    fn cmp(&self, other: &Version) -> Ordering {
        self.precedence(other).then_with(|| self.text.as_bytes().cmp(other.text.as_bytes()))
    }
}

impl PartialOrd for Version {
    fn partial_cmp(&self, other: &Version) -> Option<Ordering> {
        Some(self.cmp(other))
    }
}

impl fmt::Display for Version {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.text)
    }
}

// ------------------------------------------------------------------- constraints

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Op {
    Prefix,
    Exact,
    Greater,
    GreaterEq,
    Less,
    LessEq,
    Caret,
    Tilde,
}

/// The version of a comparator: a SemVer version or prefix, or a generic version.
#[derive(Clone, Debug)]
enum Bound {
    Semver(Semver),
    Generic(Vec<Segment>),
}

#[derive(Clone, Debug)]
struct Comparator {
    op: Op,
    bound: Bound,
}

impl Comparator {
    /// How `v` compares with the bound. `=` compares whole versions (by precedence,
    /// so build metadata is ignored); against a SemVer version a short bound is filled
    /// with zeros (`=1.2` is `=1.2.0`), against a generic one it is taken as written.
    /// Otherwise a SemVer prefix (`1.2`) compares only the numbers it gives and a
    /// generic bound only as many segments as it has.
    fn compare(&self, v: &Version) -> Ordering {
        if self.op == Op::Exact {
            return match (&self.bound, &v.semver) {
                (Bound::Semver(b), Some(a)) => {
                    let full = Semver { numbers: b.numbers, parts: 3, pre: b.pre.clone() };
                    semver_cmp(a, &full)
                }
                (Bound::Semver(b), None) => segments_cmp(&v.segments, &semver_segments(b), None),
                (Bound::Generic(b), _) => segments_cmp(&v.segments, b, None),
            };
        }
        match (&self.bound, &v.semver) {
            (Bound::Semver(b), Some(a)) => semver_cmp(a, b),
            (Bound::Semver(b), None) => {
                let limit = if b.parts < 3 { Some(b.parts) } else { None };
                segments_cmp(&v.segments, &semver_segments(b), limit)
            }
            (Bound::Generic(b), _) => segments_cmp(&v.segments, b, Some(b.len())),
        }
    }

    fn matches(&self, v: &Version) -> bool {
        let order = self.compare(v);
        match self.op {
            Op::Prefix | Op::Exact => order == Ordering::Equal,
            Op::Greater => order == Ordering::Greater,
            Op::GreaterEq => order != Ordering::Less,
            Op::Less => order == Ordering::Less,
            Op::LessEq => order != Ordering::Greater,
            Op::Caret | Op::Tilde => {
                let Bound::Semver(b) = &self.bound else { return false };
                order != Ordering::Less && upper_bound(self.op, b).is_none_or(|upper| {
                    v.semver.as_ref().map_or(Ordering::Greater, |a| semver_cmp(a, &upper))
                        == Ordering::Less
                })
            }
        }
    }

    /// The release part of the bound (segments before `~`), if it names a pre-release.
    fn prerelease_core(&self) -> Option<Vec<Segment>> {
        let segments = match &self.bound {
            Bound::Semver(b) if !b.pre.is_empty() => semver_segments(b),
            Bound::Generic(b) if b.contains(&Segment::Tilde) => b.clone(),
            _ => return None,
        };
        Some(release_part(&segments).to_vec())
    }
}

/// A SemVer version (or prefix) in the generic order: its numbers, then `~` and the
/// pre-release identifiers.
fn semver_segments(b: &Semver) -> Vec<Segment> {
    let mut out: Vec<Segment> = b.numbers[..b.parts]
        .iter()
        .map(|n| Segment::Number(alloc::format!("{}", n)))
        .collect();
    if !b.pre.is_empty() {
        out.push(Segment::Tilde);
        for ident in &b.pre {
            match ident {
                Ident::Number(n) => out.push(Segment::Number(alloc::format!("{}", n))),
                Ident::Text(t) => out.push(Segment::PreText(t.clone())),
            }
        }
    }
    out
}

/// The exclusive upper bound of `^` and `~` as a SemVer prefix, or None if it would
/// overflow (then there is none).
fn upper_bound(op: Op, b: &Semver) -> Option<Semver> {
    let [major, minor, patch] = b.numbers;
    let (numbers, parts) = match op {
        Op::Caret if major > 0 || b.parts == 1 => ([major.checked_add(1)?, 0, 0], 1),
        Op::Caret if minor > 0 || b.parts == 2 => ([0, minor.checked_add(1)?, 0], 2),
        Op::Caret => ([0, 0, patch.checked_add(1)?], 3),
        _ if b.parts >= 2 => ([major, minor.checked_add(1)?, 0], 2),
        _ => ([major.checked_add(1)?, 0, 0], 1),
    };
    Some(Semver { numbers, parts, pre: Vec::new() })
}

/// A version constraint.
#[derive(Clone, Debug)]
pub struct VersionReq {
    text: String,
    comparators: Vec<Comparator>,
}

impl VersionReq {
    pub fn parse(text: &str) -> Result<VersionReq, ReqError> {
        let trimmed = text.trim_matches(' ');
        if trimmed.is_empty() {
            return Err(ReqError::Empty);
        }
        if text.len() > MAX_LENGTH {
            return Err(ReqError::TooLong);
        }
        let mut comparators = Vec::new();
        if trimmed != "*" {
            for part in trimmed.split(',') {
                if comparators.len() == MAX_COMPARATORS {
                    return Err(ReqError::TooManyComparators);
                }
                comparators.push(parse_comparator(part.trim_matches(' '))?);
            }
        }
        Ok(VersionReq { text: String::from(trimmed), comparators })
    }

    /// True if `v` satisfies every comparator. A pre-release (SemVer `-pre` or generic
    /// `~`) satisfies a constraint only if one of its comparators names a pre-release of
    /// the same release (`>=1.0.0-rc.1` for `1.0.0-rc.2`, `>=2.0~rc1` for `2.0~rc2`).
    pub fn matches(&self, v: &Version) -> bool {
        if v.is_prerelease() {
            let core = v.release_part();
            if !self.comparators.iter().any(|c| c.prerelease_core().as_deref() == Some(core)) {
                return false;
            }
        }
        self.comparators.iter().all(|c| c.matches(v))
    }

    pub fn as_str(&self) -> &str {
        &self.text
    }
}

impl fmt::Display for VersionReq {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        f.write_str(&self.text)
    }
}

fn parse_comparator(text: &str) -> Result<Comparator, ReqError> {
    if text.is_empty() {
        return Err(ReqError::EmptyComparator);
    }
    let (op, rest) = [
        (">=", Op::GreaterEq),
        ("<=", Op::LessEq),
        ("==", Op::Exact),
        ("=", Op::Exact),
        (">", Op::Greater),
        ("<", Op::Less),
        ("^", Op::Caret),
        ("~", Op::Tilde),
    ]
    .iter()
    .find_map(|(prefix, op)| text.strip_prefix(prefix).map(|rest| (*op, rest)))
    .unwrap_or((Op::Prefix, text));
    let rest = rest.trim_start_matches(' ');
    check_text(rest).map_err(ReqError::BadVersion)?;
    let semver = parse_semver(rest, true);
    if semver.is_none() && looks_like_semver(rest) {
        return Err(ReqError::BadVersion(VersionError::BadSemver(semver_fault(rest))));
    }
    let bound = match semver {
        Some(semver) => Bound::Semver(semver),
        None if matches!(op, Op::Caret | Op::Tilde) => return Err(ReqError::NeedsSemver),
        None => Bound::Generic(segments(rest)),
    };
    Ok(Comparator { op, bound })
}
