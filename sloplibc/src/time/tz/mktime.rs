//! The search behind `mktime`: from a wall-clock time to an instant (D-016).

use super::Zone;

const MAX_CANDIDATES: usize = 64;
/// Twice the largest |offset|: every offset that can apply to a wall-clock time is in
/// effect at some instant this close to it.
const NEAR_WINDOW: i64 = 2 * 93600;
/// How far to look for an offset with the DST flag the caller asked for.
const HINT_WINDOW: i64 = 536 * 86400;

/// An offset the zone uses.
#[derive(Copy, Clone)]
struct Candidate {
    off: i64,
    isdst: bool,
    /// An instant where it is in effect.
    at: i64,
}

struct Candidates {
    items: [Candidate; MAX_CANDIDATES],
    len: usize,
}

impl Candidates {
    fn new() -> Candidates {
        Candidates { items: [Candidate { off: 0, isdst: false, at: 0 }; MAX_CANDIDATES], len: 0 }
    }

    fn as_slice(&self) -> &[Candidate] {
        &self.items[..self.len]
    }

    /// Adds an offset once; of several instants, the one nearest `target` is kept.
    /// Offsets beyond the table's size are dropped.
    fn add(&mut self, off: i64, isdst: bool, at: i64, target: i64) {
        for known in &mut self.items[..self.len] {
            if known.off == off && known.isdst == isdst {
                if at.abs_diff(target) < known.at.abs_diff(target) {
                    known.at = at;
                }
                return;
            }
        }
        if self.len < MAX_CANDIDATES {
            self.items[self.len] = Candidate { off, isdst, at };
            self.len += 1;
        }
    }

    /// Every (offset, DST flag) in effect at some instant in `lo..=hi`.
    fn collect(zone: &Zone<'_>, lo: i64, hi: i64, target: i64) -> Candidates {
        let mut found = Candidates::new();
        let first = zone.at(lo);
        found.add(first.off, first.isdst, lo, target);

        let mut rule_applies = zone.table.is_none();
        if let Some(table) = zone.table {
            let times = &table.times[..table.timecnt];
            for (&at, &index) in times.iter().zip(&table.idx) {
                if at > lo && at <= hi {
                    let k = usize::from(index);
                    found.add(table.type_off[k], table.type_dst[k], at, target);
                }
            }
            // The footer takes over from the last transition on.
            rule_applies = times.last().is_none_or(|&last| hi >= last);
        }
        if let (Some(rule), true) = (zone.rule, rule_applies) {
            found.add(rule.std_off, false, target, target);
            if let Some(dst) = &rule.dst {
                found.add(dst.off, true, target, target);
            }
        }
        found
    }
}

/// Is `local - c.off` an instant whose zone has exactly `c`'s offset and flag?
fn is_solution(zone: &Zone<'_>, local: i64, c: &Candidate) -> bool {
    let info = zone.at(local - c.off);
    info.off == c.off && info.isdst == c.isdst
}

/// The instant for the wall-clock time `local` (seconds since the epoch as if it
/// were UTC) and the caller's `isdst` hint; the rules are described at
/// [`super::mktime`]. `local` comes from `i32` fields, so its magnitude stays below
/// 2^57 and none of the sums here can overflow.
///
/// Every offset in effect within two days of `local` is a candidate; `local - off`
/// is a solution when the zone has that offset and flag at that instant.
pub(super) fn solve(zone: &Zone<'_>, local: i64, isdst: i32) -> i64 {
    let near = Candidates::collect(zone, local - NEAR_WINDOW, local + NEAR_WINDOW, local);
    let near = near.as_slice();
    let solutions = || near.iter().filter(|c| is_solution(zone, local, c));

    if isdst >= 0 {
        let want = isdst > 0;
        if let Some(t) = solutions().filter(|c| c.isdst == want).map(|c| local - c.off).min() {
            return t;
        }
        // No instant has that flag: take the nearest offset that has it. Of two
        // equally near, the first found wins.
        let wide = Candidates::collect(zone, local - HINT_WINDOW, local + HINT_WINDOW, local);
        let mut nearest: Option<&Candidate> = None;
        for c in wide.as_slice().iter().filter(|c| c.isdst == want) {
            if nearest.is_none_or(|best| c.at.abs_diff(local) < best.at.abs_diff(local)) {
                nearest = Some(c);
            }
        }
        if let Some(c) = nearest {
            return local - c.off;
        }
    }

    let t = match solutions().map(|c| local - c.off).min() {
        Some(t) => t,
        None => {
            // A gap: before the jump, the offset in effect at local - (largest
            // offset). There is always at least one candidate.
            let max_off = near.iter().map(|c| c.off).max().unwrap_or(0);
            local - zone.at(local - max_off).off
        }
    };
    // The zone has no offset of the kind asked for: presume the conventional hour.
    match isdst {
        0 => t + 3600,
        1.. => t - 3600,
        _ => t,
    }
}
