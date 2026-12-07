//! Stage 8 #7 (D-090) generated inputs: NAME@SPEC arguments, alias selection
//! against an independent brute-force oracle, and the multi-version resolver
//! against a separately written subset-enumeration oracle.
use super::{mutate, Rng};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::{
    resolver::{self, Package, Requirement},
    version::Version,
    versions::{self, Spec, Target},
};

pub(super) fn specs(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let names = ["xyz", "a", "lib.so", "a+b", "x_y", "-x", "", "../x", "é"];
    let tails = ["", "@", "@1", "@1.2", "@1.2.3", "@1.0.0-rc.1", "@1.0.0+b.1", "@2024.1", "@>=1", "@1..2", "@@1", "@1@2", "@~1"];
    for i in 0..count {
        let mut text = format!("{}{}", rng.pick(&names), rng.pick(&tails)).into_bytes();
        if rng.chance(40) {
            mutate(rng, &mut text);
        }
        let Ok(text) = core::str::from_utf8(&text) else {
            continue;
        };
        let first = Spec::parse(text);
        if format!("{:?}", first) != format!("{:?}", Spec::parse(text)) {
            return Err(format!("spec nondeterminism {}", i));
        }
        let (name, version) = match text.split_once('@') {
            Some((n, v)) => (n, Some(v)),
            None => (text, None),
        };
        let valid = spam::database::identifier(name) && version.is_none_or(|v| Version::parse(v).is_ok());
        match first {
            Ok(spec) => {
                *accepted += 1;
                if !valid || spec.text() != text || spec.name != name || spec.version.as_deref() != version {
                    return Err(format!("spec accepted inconsistently {}: {}", i, text));
                }
            }
            Err(_) if valid => return Err(format!("spec rejected valid input {}: {}", i, text)),
            Err(_) => {}
        }
    }
    Ok(())
}

/// One generated version with its oracle order key.
#[derive(Clone)]
struct Gen {
    text: String,
    semver: Option<([u64; 3], usize, usize)>,
}
const PRE: [&str; 4] = ["alpha", "alpha.1", "beta", "rc.1"];
const BUILD: [&str; 2] = ["b1", "b2"];
const GENERIC: [&str; 5] = ["1", "1.2", "0.1", "2024.1", "9.6p1"];
fn generate(rng: &mut Rng) -> Gen {
    if rng.chance(15) {
        return Gen {
            text: rng.pick(&GENERIC).to_string(),
            semver: None,
        };
    }
    let n = [rng.below(3) as u64, rng.below(3) as u64, rng.below(3) as u64];
    // Pre-release rank: index into PRE, or PRE.len() for a release (highest).
    let pre = if rng.chance(35) { rng.below(PRE.len()) } else { PRE.len() };
    let build = if rng.chance(20) { 1 + rng.below(BUILD.len()) } else { 0 };
    let mut text = format!("{}.{}.{}", n[0], n[1], n[2]);
    if pre < PRE.len() {
        text.push('-');
        text.push_str(PRE[pre]);
    }
    if build > 0 {
        text.push('+');
        text.push_str(BUILD[build - 1]);
    }
    Gen {
        text,
        semver: Some((n, pre, build)),
    }
}
/// Brute force: the best member of a series by the oracle's own order key.
fn oracle_pick(set: &[Gen], members: &[usize]) -> Option<usize> {
    let key = |i: usize| set[i].semver.unwrap();
    let better = |a: usize, b: usize| {
        let (x, y) = (key(a), key(b));
        (x.0, x.1, x.2) > (y.0, y.1, y.2)
    };
    let releases: Vec<usize> = members.iter().copied().filter(|&i| key(i).1 == PRE.len()).collect();
    let pool = if releases.is_empty() { members.to_vec() } else { releases };
    pool.iter()
        .copied()
        .find(|&a| pool.iter().all(|&b| a == b || better(a, b)))
}

pub(super) fn aliases(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let mut set: Vec<Gen> = Vec::new();
        for _ in 0..1 + rng.below(6) {
            let g = generate(rng);
            if !set.iter().any(|x| x.text == g.text) {
                set.push(g);
            }
        }
        let default = rng.below(set.len());
        let versions: Vec<Version> = set.iter().map(|g| Version::parse(&g.text).unwrap()).collect();
        let actual = versions::aliases("xyz", &versions, default);
        let mut expected: BTreeMap<String, Target> = BTreeMap::new();
        expected.insert("xyz".to_string(), Target::Entry(default));
        for (j, g) in set.iter().enumerate() {
            expected.insert(format!("xyz@{}", g.text), Target::Root(j));
        }
        for g in &set {
            let Some((n, _, _)) = g.semver else { continue };
            for (key, parts) in [(format!("{}", n[0]), 1), (format!("{}.{}", n[0], n[1]), 2)] {
                let alias = format!("xyz@{}", key);
                if expected.contains_key(&alias) {
                    continue; // an exact version with this text wins
                }
                let members: Vec<usize> = (0..set.len())
                    .filter(|&j| set[j].semver.is_some_and(|(m, _, _)| m[..parts] == n[..parts]))
                    .collect();
                let pick = oracle_pick(&set, &members).ok_or(format!("oracle empty series {}", i))?;
                expected.insert(alias, Target::Entry(pick));
            }
        }
        if actual != expected {
            let texts: Vec<&str> = set.iter().map(|g| g.text.as_str()).collect();
            return Err(format!("alias oracle mismatch {}: {:?}", i, texts));
        }
        for (alias, target) in &actual {
            let spec = alias.strip_prefix("xyz@");
            if let (Some(spec), Target::Entry(j) | Target::Root(j)) = (spec, target) {
                if versions::select(&versions, spec) != Some(*j) {
                    return Err(format!("select disagrees with alias {} at {}", alias, i));
                }
            }
        }
        *accepted += actual.len();
    }
    Ok(())
}

/// Oracle model: (name, version number), requirements (name, at-least, at-most).
type Node = (char, u64);
struct Model {
    nodes: Vec<Node>,
    needs: Vec<Vec<(char, u64, u64)>>,
    /// a@2 conflicts with every a version below 2.
    self_conflict: bool,
}
impl Model {
    fn valid(&self, chosen: &[usize]) -> bool {
        for &x in chosen {
            for &(name, lo, hi) in &self.needs[x] {
                if !chosen.iter().any(|&y| self.nodes[y].0 == name && (lo..=hi).contains(&self.nodes[y].1)) {
                    return false;
                }
            }
            for &y in chosen {
                if x != y && self.nodes[x] == self.nodes[y] {
                    return false;
                }
                if self.self_conflict && self.nodes[x] == ('a', 2) && self.nodes[y].0 == 'a' && self.nodes[y].1 < 2 {
                    return false;
                }
            }
        }
        true
    }
}
pub(super) fn resolver(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let lo = 1 + rng.below(3) as u64;
        let hi = 1 + rng.below(3) as u64;
        let mask = rng.below(16);
        let transitive = rng.chance(40);
        let self_conflict = rng.chance(40);
        let mut model = Model {
            nodes: vec![('r', 1)],
            needs: vec![vec![('a', lo, u64::MAX), ('b', 0, hi)]],
            self_conflict,
        };
        let mut packages = vec![{
            let mut p = Package::parse("[package]\nname='root'\nversion='1.0.0'\n[dependencies]\nruntime=[]\nbuild=[]\noptional=[]\n", false).unwrap();
            p.runtime = vec![
                Requirement::parse(&format!("a@>={}.0.0", lo)).unwrap(),
                Requirement::parse(&format!("b@<={}.0.0", hi)).unwrap(),
            ];
            p
        }];
        for (bit, name, v) in [(0, 'a', 1u64), (1, 'a', 2), (2, 'b', 1), (3, 'b', 2)] {
            if mask & (1 << bit) == 0 {
                continue;
            }
            let mut p = packages[0].clone();
            p.name = name.to_string();
            p.version = Version::parse(&format!("{}.0.0", v)).unwrap();
            p.runtime.clear();
            let mut needs = Vec::new();
            if name == 'a' && transitive {
                p.runtime.push(Requirement::parse(&format!("b@={}.0.0", v)).unwrap());
                needs.push(('b', v, v));
            }
            if name == 'a' && v == 2 && self_conflict {
                p.conflicts.push(Requirement::parse("a@<2.0.0").unwrap());
            }
            packages.push(p);
            model.nodes.push((name, v));
            model.needs.push(needs);
        }
        // A random subset of the present candidates is already installed.
        let keep: Vec<usize> = (1..packages.len()).filter(|_| rng.chance(30)).collect();
        let n = packages.len() - 1;
        let expected = (0u32..1 << n).any(|subset| {
            let chosen: Vec<usize> = core::iter::once(0)
                .chain((1..=n).filter(|j| subset & (1 << (j - 1)) != 0))
                .collect();
            keep.iter().all(|k| chosen.contains(k)) && model.valid(&chosen)
        });
        let result = resolver::solve(&packages, 0, &keep);
        if result.is_ok() != expected {
            return Err(format!(
                "multi-version resolver oracle mismatch {} (mask {}, keep {:?}, lo {}, hi {}, transitive {}, conflict {})",
                i, mask, keep, lo, hi, transitive, self_conflict
            ));
        }
        if let Ok(selected) = result {
            *accepted += 1;
            if !selected.contains(&0)
                || !keep.iter().all(|k| selected.contains(k))
                || !model.valid(&selected)
            {
                return Err(format!("multi-version resolver invalid solution {}", i));
            }
            let chosen: Vec<Package> = selected.iter().map(|&j| packages[j].clone()).collect();
            if resolver::graph(&chosen).is_err() {
                return Err(format!("multi-version resolver graph {}", i));
            }
        }
    }
    Ok(())
}
