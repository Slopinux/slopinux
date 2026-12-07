//! Generated dependency metadata plus a separately calculated small solver oracle.
use super::{mutate, Rng};
use alloc::{
    format,
    string::{String, ToString},
    vec,
    vec::Vec,
};
use spam::resolver::{self, Package, Requirement};

fn pkg(name: &str, version: u64, deps: Vec<Requirement>) -> Package {
    Package {
        name: name.to_string(),
        version: spam::version::Version::parse(&format!("{}.0.0", version)).unwrap(),
        runtime: deps,
        build: Vec::new(),
        optional: Vec::new(),
        provides: Vec::new(),
        conflicts: Vec::new(),
        with_optional: false,
    }
}
pub(super) fn run(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    for i in 0..count {
        let lo = 1 + rng.below(3) as u64;
        let hi = 1 + rng.below(3) as u64;
        let mask = rng.below(16);
        let transitive = rng.chance(50);
        let p0 = pkg(
            "app",
            1,
            vec![
                Requirement::parse(&format!("a@>={}.0.0", lo)).unwrap(),
                Requirement::parse(&format!("b@<={}.0.0", hi)).unwrap(),
            ],
        );
        let mut packages = vec![p0];
        for (bit, name, v) in [(0, "a", 1), (1, "a", 2), (2, "b", 1), (3, "b", 2)] {
            if mask & (1 << bit) != 0 {
                packages.push(pkg(
                    name,
                    v,
                    if name == "a" && transitive {
                        vec![Requirement::parse(&format!("b@={}.0.0", v)).unwrap()]
                    } else {
                        Vec::new()
                    },
                ));
            }
        }
        // Several versions may coexist (Stage 8 #7, D-090): the chosen a needs its
        // own b@=a when transitive, and the root's b@<=hi may be another b.
        let a_present = |v: u64| mask & (1 << (v - 1)) != 0;
        let b_present = |v: u64| mask & (1 << (v + 1)) != 0;
        let expected = (1..=2u64).any(|a| a_present(a) && a >= lo && (!transitive || b_present(a)))
            && (1..=2u64).any(|b| b_present(b) && b <= hi);
        let result = resolver::solve(&packages, 0, &[]);
        if result.is_ok() != expected {
            return Err(format!("resolver oracle mismatch {} mask {}", i, mask));
        }
        if let Ok(ref selected) = result {
            *accepted += 1;
            let chosen: Vec<_> = selected.iter().map(|&j| packages[j].clone()).collect();
            if resolver::graph(&chosen).is_err() || !selected.contains(&0) {
                return Err(format!("resolver invalid solution {}", i));
            }
        }
        if format!("{:?}", result) != format!("{:?}", resolver::solve(&packages, 0, &[])) {
            return Err(format!("resolver nondeterminism {}", i));
        }
        let mut text=format!("[package]\nname='app'\nversion='1.0.0'\nprovides=['cap@{}.0.0']\nconflicts=['bad@<{}.0.0']\n[dependencies]\nruntime=['a@>={}.0.0']\nbuild=[]\noptional=['extra']\n",lo,hi,lo).into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut text);
        }
        if let Ok(text) = core::str::from_utf8(&text) {
            let a = Package::parse(text, i % 3 == 0);
            let b = Package::parse(text, i % 3 == 0);
            if format!("{:?}", a) != format!("{:?}", b) {
                return Err(format!("dependency metadata nondeterminism {}", i));
            }
            if let Ok(p) = a {
                let _ = resolver::graph(&[p]);
            }
        }
        let mut req = format!("a@>={}.0.0,<{}.0.0", lo, hi + 1).into_bytes();
        if i % 2 == 1 {
            mutate(rng, &mut req);
        }
        if let Ok(text) = core::str::from_utf8(&req) {
            if format!("{:?}", Requirement::parse(text))
                != format!("{:?}", Requirement::parse(text))
            {
                return Err(format!("dependency parse nondeterminism {}", i));
            }
        }
    }
    Ok(())
}
