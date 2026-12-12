//! Review of D-129 (P2-1): the symbolic-link check that packages, alias trees and
//! source archives share (`package::validate_views` / `package::dangling`, reached
//! here through `database::check_links`) is compared with a separately kept
//! reference: D-096's resolution as written before its cost was bounded, over
//! joined path strings (links expanded before `..`; at most 40 links and 8,192
//! steps per link, 128 levels and 4,096 bytes). Generated trees mix chains around
//! the 40-link bound, long `./` walks around the step bound, a target that follows
//! one link up to 44 times in a row, cycles, escapes,
//! files used as directories, missing components, over-long resolutions and
//! malformed targets. Both must agree on refusal and on the first dangling link.
use super::Rng;
use alloc::collections::{BTreeMap, VecDeque};
use alloc::format;
use alloc::string::{String, ToString};
use alloc::vec;
use alloc::vec::Vec;
use spam::database::{check_links, Clash, File, Reason, Record, Tree};
use spam::package;

#[derive(Clone, PartialEq, Eq, Debug)]
pub(super) enum Node {
    Dir,
    File,
    Link(String),
}

/// The reference check over a tree whose paths and parents are valid: Err(())
/// when a link is refused, else the first link (in path order) whose resolution
/// meets a missing component.
pub(super) fn reference(tree: &BTreeMap<String, Node>) -> Result<Option<String>, ()> {
    for node in tree.values() {
        if let Node::Link(t) = node {
            if t.is_empty()
                || t.len() > 4095
                || t.starts_with('/')
                || t.chars().any(char::is_control)
                || t.split('/').any(|p| p.is_empty() || p.len() > 255)
            {
                return Err(());
            }
        }
    }
    let mut dangling = None;
    for (path, node) in tree {
        let Node::Link(target) = node else { continue };
        let mut at: Vec<&str> = path.rsplit_once('/').map_or(Vec::new(), |(p, _)| p.split('/').collect());
        let mut pending: VecDeque<&str> = target.split('/').collect();
        let (mut hops, mut steps) = (0, 0);
        while let Some(part) = pending.pop_front() {
            steps += 1;
            if steps > 8192 {
                return Err(());
            }
            match part {
                "." => {}
                ".." => {
                    at.pop().ok_or(())?;
                }
                name => {
                    at.push(name);
                    if at.len() > 128 || at.iter().map(|c| c.len() + 1).sum::<usize>() > 4096 {
                        return Err(());
                    }
                    match tree.get(&at.join("/")) {
                        Some(Node::Link(to)) => {
                            hops += 1;
                            if hops > 40 {
                                return Err(());
                            }
                            at.pop();
                            for c in to.split('/').rev() {
                                pending.push_front(c);
                            }
                        }
                        Some(Node::File) if !pending.is_empty() => return Err(()),
                        Some(_) => {}
                        None => {
                            dangling.get_or_insert_with(|| path.clone());
                        }
                    }
                }
            }
        }
    }
    Ok(dangling)
}

const DIRS: [&str; 3] = ["a", "b", "c"];
const LEAVES: [&str; 8] = ["f", "g", "l0", "l1", "l2", "l3", "l4", "l5"];
const PARTS: [&str; 14] = ["..", "..", ".", "a", "b", "c", "f", "g", "m", "l0", "l1", "l2", "l3", "l4"];

fn add(tree: &mut BTreeMap<String, Node>, parent: &str, leaf: &str, node: Node) {
    let path = if parent.is_empty() { leaf.to_string() } else { format!("{}/{}", parent, leaf) };
    tree.entry(path).or_insert(node);
}

/// A target from random components, or one of the shapes near a bound.
fn target(rng: &mut Rng, long: &str) -> String {
    match rng.below(20) {
        0 => "x/../".repeat(rng.below(830)) + rng.pick(&["l0", "a", "m", ".."]),
        1 => "m/".repeat(118 + rng.below(16)) + "m",
        2 => {
            let mut t = String::from(long);
            for _ in 0..rng.below(16) {
                t.push('/');
                t.push_str(long);
            }
            t
        }
        3 => rng.pick(&["", "/a", "a//b", "a/", "../", "a\u{1}"]).to_string(),
        4 => "n".repeat(250 + rng.below(10)),
        _ => {
            let n = 1 + rng.below(6);
            let parts: Vec<&str> = (0..n).map(|_| *rng.pick(&PARTS)).collect();
            parts.join("/")
        }
    }
}

fn generate(rng: &mut Rng) -> BTreeMap<String, Node> {
    let mut tree = BTreeMap::new();
    let mut dirs = vec![String::new()];
    for _ in 0..rng.below(6) {
        let mut path = String::new();
        for _ in 0..1 + rng.below(3) {
            if !path.is_empty() {
                path.push('/');
            }
            path.push_str(rng.pick(&DIRS));
            if !tree.contains_key(&path) {
                tree.insert(path.clone(), Node::Dir);
                dirs.push(path.clone());
            }
        }
    }
    let long = "N".repeat(255);
    if rng.chance(5) {
        // A deep directory with long names: resolutions near 4,096 bytes.
        let mut path = String::from("d");
        tree.insert(path.clone(), Node::Dir);
        for _ in 0..rng.below(15) {
            path = format!("{}/{}", path, &long[..240]);
            tree.insert(path.clone(), Node::Dir);
        }
        dirs.push(path);
    }
    if rng.chance(15) {
        // A chain around the 40-link bound, ending in a cycle, an escape, a
        // missing name or a directory; or five links stepping through `.` around
        // the 8,192-step bound (5 x 1,629 to 5 x 1,648 steps; a target stays
        // within 4,095 bytes).
        let walk = rng.chance(40);
        let n = if walk { 5 } else { 35 + rng.below(10) };
        let pad = if walk { "./".repeat(1628 + rng.below(20)) } else { String::new() };
        for i in 0..n {
            let next = if i + 1 < n { format!("c{:02}", i + 1) } else { rng.pick(&["c00", "..", "m", "a", "c00/x"]).to_string() };
            tree.insert(format!("c{:02}", i), Node::Link(format!("{}{}", pad, next)));
        }
    }
    if rng.chance(10) {
        // One target that follows a link 38 to 44 times in a row, not nested.
        tree.insert(String::from("s"), Node::Link(String::from(".")));
        tree.insert(String::from("r"), Node::Link("s/".repeat(38 + rng.below(7)) + "f"));
    }
    for _ in 0..rng.below(10) {
        let parent = rng.pick(&dirs).clone();
        let leaf = *rng.pick(&LEAVES);
        let node = if leaf.starts_with('l') { Node::Link(target(rng, &long)) } else { Node::File };
        add(&mut tree, &parent, leaf, node);
    }
    tree
}

fn file(path: &str, node: &Node) -> File {
    let (kind, mode, target) = match node {
        Node::Dir => ("directory", 0o755, ""),
        Node::File => ("file", 0o644, ""),
        Node::Link(t) => ("symlink", 0o777, t.as_str()),
    };
    File {
        path: path.to_string(),
        kind: kind.to_string(),
        mode,
        size: target.len(),
        hash: "0".repeat(64),
        target: target.to_string(),
    }
}

pub(super) fn run(rng: &mut Rng, count: u64, accepted: &mut usize) -> Result<(), String> {
    let record = Record {
        name: String::from("n"),
        version: String::from("1.0.0"),
        archive: "0".repeat(64),
        key: "0".repeat(64),
        reason: Reason::Explicit,
        protected: false,
        with_optional: false,
        files: Vec::new(),
        repository: None,
    };
    for i in 0..count {
        let tree = generate(rng);
        let files: Vec<File> = tree.iter().map(|(p, n)| file(p, n)).collect();
        let merged: Tree = files.iter().map(|f| (f.path.as_str(), (&record, f))).collect();
        let want = reference(&tree);
        let got = match check_links(&merged, true) {
            Ok(()) => Ok(None),
            Err(Clash::Dangling { path, .. }) => Ok(Some(path)),
            Err(Clash::Links(package::Error::Symlink)) => Err(()),
            Err(other) => return Err(format!("links input {}: unexpected {:?} for {:?}", i, other, tree)),
        };
        let any = match check_links(&merged, false) {
            Ok(()) => Ok(()),
            Err(Clash::Links(package::Error::Symlink)) => Err(()),
            Err(other) => return Err(format!("links input {}: unexpected {:?} for {:?}", i, other, tree)),
        };
        if got != want || any != want.clone().map(|_| ()) {
            return Err(format!(
                "links input {}: got {:?} and {:?}, the reference says {:?}, for {:?}",
                i, got, any, want, tree
            ));
        }
        if want.is_ok() {
            *accepted += 1;
        }
    }
    Ok(())
}
