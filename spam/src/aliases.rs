//! The per-generation `aliases/` directory (Stage 8 #7, D-090 as amended by the
//! owner on 2026-12-06). Every exact entry `name@version` is a directory tree built
//! like `tree/`: that version's files plus the files of its dependency closure, each
//! file a link to its immutable store object, package symlinks with their relative
//! targets. `name`, `name@M` and `name@M.m` are symlinks to an exact entry. No
//! package file is ever copied into an alias tree.
use crate::{
    database::{self, Clash, Database, Tree},
    fs::{self, Error, Fd, Policy, Result},
    resolver::Graph,
    store::{self, Hook},
    versions::{self, Link},
};
use alloc::{
    collections::BTreeMap,
    format,
    string::{String, ToString},
    vec::Vec,
};
use sloplibc::ffi;

/// Entries below one exact alias directory. Every closure is a subset of the
/// installed records, which hold at most `database::MAX_FILES` entries together,
/// so a valid database never reaches it; it is checked so that the bound holds
/// whatever the inputs.
pub const MAX_TREE_ENTRIES: usize = database::MAX_FILES;
/// Filesystem entries in one generation's `aliases/` directory: every exact alias
/// directory, every entry below it and every partial alias link. Chosen from the
/// measurement recorded in D-090 (2026-12-06 amendment).
pub const MAX_ENTRIES: usize = 65_536;

/// One exact alias: the record it names, its dependency closure (record indices,
/// sorted, the record itself included) and the merged, validated tree.
pub struct Alias<'a> {
    pub record: usize,
    pub members: Vec<usize>,
    pub files: Tree<'a>,
}

/// The complete, validated `aliases/` directory of one database.
pub struct Layout<'a> {
    /// Exact entries `name@version` -> their trees.
    pub trees: BTreeMap<String, Alias<'a>>,
    /// Partial entries (`name`, `name@M`, `name@M.m`) -> the exact entry they link to.
    pub links: BTreeMap<String, String>,
    /// Every filesystem entry below `aliases/`.
    pub entries: usize,
}

/// The records an alias tree contains: `record` and every record reached from it
/// through the dependency graph's edges, each edge already resolved to the version
/// the graph uses for it (the newest installed match, D-090). Sorted.
pub fn closure(graph: &Graph, record: usize) -> Vec<usize> {
    let mut members = graph.closure(record, false);
    members.push(record);
    members.sort_unstable();
    members
}

/// The refusal for an alias tree whose dependency closure cannot form one tree.
/// It names the alias and the packages involved.
///
/// OWNER TO CONFIRM (D-090 amendment, 2026-12-06): two members of one closure that
/// provide the same path (other than a directory with equal modes) refuse the
/// whole operation, like a conflict in the active tree. The alternative is to build
/// that alias tree without the conflicting dependency files and report it.
/// Likewise a link that does not resolve inside its alias tree is refused.
fn refused(alias: &str, members: &[usize], db: &Database, clash: Clash) -> Error {
    let closure = members
        .iter()
        .map(|&m| db.packages[m].identity())
        .collect::<Vec<_>>()
        .join(", ");
    Error::Conflict(match clash {
        Clash::Path {
            path,
            first,
            second,
        } => format!(
            "aliases/{}/{}: provided differently by {} and {} in the dependency closure of {} ({})",
            alias, path, first, second, alias, closure
        ),
        Clash::Parent {
            path,
            owner,
            parent,
        } => format!(
            "aliases/{}/{}: {} places it below a non-directory of {} in the dependency closure of {} ({})",
            alias, path, owner, parent, alias, closure
        ),
        Clash::Links(e) => format!(
            "aliases/{}: unsafe link graph ({:?}) in the dependency closure of {} ({})",
            alias, e, alias, closure
        ),
        Clash::Dangling { path, owner } => format!(
            "aliases/{}/{}: link of {} does not resolve inside the alias tree; the dependency closure of {} is {}",
            alias, path, owner, alias, closure
        ),
    })
}

/// Plan and validate every alias of `db`; `graph` is its dependency graph (record
/// indices in database order). Pure: no I/O. Each tree gets the validation the
/// active tree gets (file conflicts, shared directories only with equal modes, the
/// merged link graph), and every link must resolve inside its tree.
pub fn layout<'a>(db: &'a Database, graph: &Graph) -> Result<Layout<'a>> {
    if graph.count != db.packages.len() {
        return Err(Error::Invalid("dependency graph does not match the database"));
    }
    // First every tree's paths and both bounds, so that an oversized generation
    // is refused before any (costlier) link validation; then every link graph.
    let mut planned = Vec::new();
    let mut entries = 0usize;
    for (i, record) in db.packages.iter().enumerate() {
        let alias = record.identity();
        let members = closure(graph, i);
        let files = database::merge_paths(members.iter().map(|&m| &db.packages[m]))
            .map_err(|clash| refused(&alias, &members, db, clash))?;
        if files.len() > MAX_TREE_ENTRIES {
            return Err(Error::Invalid("an alias tree exceeds 4,096 entries"));
        }
        entries += 1 + files.len();
        if entries > MAX_ENTRIES {
            return Err(Error::Invalid(
                "alias trees exceed 65,536 entries in one generation",
            ));
        }
        planned.push((alias, i, members, files));
    }
    let mut links = BTreeMap::new();
    for (alias, link) in versions::table(db)? {
        match link {
            Link::Entry(exact) => {
                links.insert(alias, exact);
                entries += 1;
            }
            // Exact entries are the trees.
            Link::Store(_) if planned.iter().any(|(a, ..)| *a == alias) => {}
            Link::Store(_) => return Err(Error::Invalid("alias table")),
        }
    }
    if entries > MAX_ENTRIES {
        return Err(Error::Invalid(
            "alias trees exceed 65,536 entries in one generation",
        ));
    }
    let mut trees = BTreeMap::new();
    for (alias, record, members, files) in planned {
        database::check_links(&files, true).map_err(|clash| refused(&alias, &members, db, clash))?;
        trees.insert(
            alias,
            Alias {
                record,
                members,
                files,
            },
        );
    }
    Ok(Layout {
        trees,
        links,
        entries,
    })
}

/// The link text of a table entry: an exact alias's own files live in the store
/// object `state/store/DIGEST/root`, a partial alias links to its exact entry.
pub fn target(link: &Link, state: &str) -> String {
    match link {
        Link::Store(archive) => format!("{}/store/{}/root", state, archive),
        Link::Entry(entry) => entry.clone(),
    }
}

/// Fill a new, empty aliases directory and sync it: one synced tree per exact
/// alias (checkpoint `alias-tree-written` after each), then the partial links.
/// Each exact alias directory gets the scope's directory mode (D-093: 0700 in a
/// user scope, 0755 in the system scope); entries below it keep package modes.
pub fn build(dir: &Fd, layout: &Layout, state: &str, policy: Policy, hook: Hook) -> Result<()> {
    for (alias, tree) in &layout.trees {
        let root = dir.mkdir_mode(alias, policy.dir_mode())?;
        store::build_tree(&root, &tree.files, state)?;
        hook("alias-tree-written")?;
    }
    for (alias, exact) in &layout.links {
        dir.link(alias, exact)?;
    }
    dir.sync()
}

/// Check one partial entry: a symlink owned by the scope's owner (D-093: the
/// caller, or root in the system scope) with exactly the expected text.
pub fn check_entry(dir: &Fd, alias: &str, link: &str, policy: Policy) -> Result<()> {
    let st = fs::lstat(dir, alias).map_err(|_| Error::Dirty(format!("aliases/{}", alias)))?;
    if st.st_uid != policy.owner()
        || st.st_mode & ffi::S_IFMT != ffi::S_IFLNK
        || dir.readlink(alias)? != link
    {
        return Err(Error::Dirty(format!("aliases/{}", alias)));
    }
    Ok(())
}

/// Open an exact alias directory: a real directory owned by the scope's owner
/// with the scope's directory mode (0700 user, 0755 system).
pub fn open_tree(dir: &Fd, alias: &str, policy: Policy) -> Result<Fd> {
    let dirty = || Error::Dirty(format!("aliases/{}", alias));
    let st = fs::lstat(dir, alias).map_err(|_| dirty())?;
    if st.st_uid != policy.owner()
        || st.st_mode & ffi::S_IFMT != ffi::S_IFDIR
        || st.st_mode & 0o7777 != policy.dir_mode()
    {
        return Err(dirty());
    }
    dir.dir(alias)
}

/// Report a dirty path inside the alias tree `alias` with its full path.
pub fn inside(alias: &str, e: Error) -> Error {
    match e {
        Error::Dirty(path) => Error::Dirty(format!("aliases/{}/{}", alias, path)),
        e => e,
    }
}

/// Check one exact alias tree completely, as the active tree is checked: every
/// entry present with the right type, link text, mode and owner, nothing extra.
pub fn audit_tree(
    dir: &Fd,
    alias: &str,
    tree: &Alias,
    state: &str,
    shown_aliases: &str,
    policy: Policy,
) -> Result<()> {
    let root = open_tree(dir, alias, policy)?;
    let shown = format!("{}/{}", shown_aliases, alias);
    store::audit_profile(&root, "", &tree.files, state, &shown, policy.owner()).map_err(|e| inside(alias, e))
}

/// The directory must hold exactly the expected entries: a missing, modified or
/// unmanaged entry at any depth is reported like a dirty active tree.
pub fn audit(dir: &Fd, layout: &Layout, state: &str, shown: &str, policy: Policy) -> Result<()> {
    let st = dir.stat()?;
    if st.st_uid != policy.owner() || st.st_mode & 0o7777 != policy.dir_mode() {
        return Err(Error::Dirty("aliases".to_string()));
    }
    let mut expected: Vec<&String> = layout.trees.keys().chain(layout.links.keys()).collect();
    expected.sort();
    let actual = dir.children(shown)?;
    if !actual.iter().eq(expected.iter().copied()) {
        return Err(Error::Dirty(
            "missing or unmanaged entries in aliases".to_string(),
        ));
    }
    for (alias, tree) in &layout.trees {
        audit_tree(dir, alias, tree, state, shown, policy)?;
    }
    for (alias, exact) in &layout.links {
        check_entry(dir, alias, exact, policy)?;
    }
    Ok(())
}
