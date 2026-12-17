//! Planned state changes of an open store (Stage 8 #5–#7). Every plan audits the
//! old state first and returns a complete, validated database; `Store::publish`
//! then commits it with the single generation-pointer rename.
use crate::{
    aliases,
    database::{Database, Reason},
    fs::{Error, Result},
    resolver,
    store::Store,
    versions::{self, Bare, Spec},
};
use alloc::{collections::BTreeSet, format, string::String, vec::Vec};

impl Store {
    /// The new merged tree (default versions only), bounds, dependency graph and
    /// every alias tree with its bounds, all before anything is staged.
    pub(crate) fn validated(&self, db: Database) -> Result<Database> {
        self.validated_claimed(db, &BTreeSet::new())
    }
    fn validated_claimed(&self, db: Database, claimed: &BTreeSet<String>) -> Result<Database> {
        db.owners()?;
        db.check_limits()?;
        let graph = resolver::graph_claimed(&self.packages(&db)?, claimed)?;
        aliases::layout(&db, &graph)?;
        Ok(db)
    }
    /// Remove one record. A bare NAME must name the only installed version; a
    /// pinned version is refused; a removed default moves to the newest remaining
    /// version, release preferred. The remaining graph is checked under the
    /// claimed-name rule of `install` (D-114; issue #180): a requirement on a
    /// name a configured repository lists as a package is satisfied only by a
    /// package of that name, never by another package's `provides`.
    pub fn plan_remove(&self, spec: &Spec) -> Result<Database> {
        self.audit()?;
        let at = versions::find(&self.db, spec, Bare::Unique)?;
        let mut db = self.db.clone();
        db.packages.remove(at);
        db.selections = versions::reselect(&self.db.selections, &db.packages, None)?;
        let claims = crate::repo_cli::claims(&self.target)?;
        let mut claimed = claims.names;
        if claims.all {
            for package in self.packages(&db)? {
                for r in package.requirements() {
                    claimed.insert(r.name.clone());
                }
            }
        }
        self.validated_claimed(db, &claimed)
    }
    /// Remove every dependency record unreachable from an explicit, protected or
    /// pinned record, all in one generation.
    pub fn plan_autoremove(&self) -> Result<Database> {
        self.audit()?;
        let graph = self.graph(&self.db)?;
        let roots: Vec<_> = self
            .db
            .packages
            .iter()
            .enumerate()
            .filter(|(_, p)| p.reason == Reason::Explicit || p.protected || self.db.is_pinned(p))
            .map(|(i, _)| i)
            .collect();
        let live = graph.reachable(&roots);
        let mut db = self.db.clone();
        db.packages = db
            .packages
            .into_iter()
            .enumerate()
            .filter(|(i, _)| live[*i])
            .map(|(_, p)| p)
            .collect();
        db.selections = versions::reselect(&self.db.selections, &db.packages, None)?;
        self.validated(db)
    }
    /// Change the base reason or protection of one record (bare NAME: default).
    pub fn plan_reason(
        &self,
        spec: &Spec,
        reason: Option<Reason>,
        protected: Option<bool>,
    ) -> Result<Database> {
        self.audit()?;
        let at = versions::find(&self.db, spec, Bare::Default)?;
        let mut db = self.db.clone();
        let p = &mut db.packages[at];
        if let Some(reason) = reason {
            p.reason = reason;
        }
        if let Some(protected) = protected {
            p.protected = protected;
        }
        Ok(db)
    }
    /// Make the version named by SPEC the default (`use`) or pin it (`pin`).
    /// A pinned name refuses a different version; the new merged tree is
    /// validated before anything is staged.
    pub fn plan_select(&self, spec: &Spec, pin: bool) -> Result<Database> {
        self.audit()?;
        let at = versions::find(&self.db, spec, Bare::Default)?;
        let version = self.db.packages[at].version.clone();
        let mut db = self.db.clone();
        let s = db
            .selections
            .iter_mut()
            .find(|s| s.name == spec.name)
            .ok_or(Error::Invalid("database selection"))?;
        if s.pinned && s.default != version {
            return Err(Error::Pinned(format!(
                "{} is pinned; run spam unpin {} first",
                versions::identity(&s.name, &s.default),
                s.name
            )));
        }
        s.default = version;
        s.pinned |= pin;
        self.validated(db)
    }
    /// Clear a pin; the default version stays.
    pub fn plan_unpin(&self, name: &str) -> Result<Database> {
        self.audit()?;
        let mut db = self.db.clone();
        let s = db
            .selections
            .iter_mut()
            .find(|s| s.name == name)
            .ok_or_else(|| Error::Missing(name.into()))?;
        s.pinned = false;
        Ok(db)
    }
}
