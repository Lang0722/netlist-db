//! Which level's binding of a name is used: the `.option parhier` rule
//! ([`ParHier`]), for parameters and for functions, and the reads that HSPICE
//! would not make (kept by the [`Session`](super::session::Session)).

use super::{
    scope::{ParHier, Scope},
    session::FarRead,
    statements::Func,
};

impl<'p> Scope<'p> {
    /// This level, then the levels above it
    #[inline]
    pub(super) fn levels(&self) -> impl Iterator<Item = &Scope<'p>> {
        let mut level = Some(self);
        core::iter::from_fn(move || {
            let s = level?;
            level = s.parent;
            Some(s)
        })
    }

    /// How many levels are above this one
    #[inline]
    pub(super) fn height(&self) -> usize {
        self.levels().count() - 1
    }

    /// The level whose binding of `key` is used
    pub(super) fn find(&self, key: &str) -> Option<&Scope<'p>> {
        self.find_at(key).map(|(_, scope)| scope)
    }

    /// The level whose binding of `key` is used, and how many levels it is above
    /// this one
    #[inline]
    pub(super) fn find_at(&self, key: &str) -> Option<(usize, &Scope<'p>)> {
        let mut levels = self.levels().enumerate().filter(|(_, s)| s.binds(key));
        match self.parhier {
            ParHier::Local => levels.next(),
            ParHier::Global => levels.last(),
        }
    }

    /// The function `name` that is used here, and the level that holds it
    pub(super) fn func(&self, name: &str) -> Option<(&Scope<'p>, &Func)> {
        let mut levels = self
            .levels()
            .enumerate()
            .filter_map(|(at, s)| s.statements.funcs.get(name).map(|f| (at, s, f)));
        let (at, holder, f) = match self.parhier {
            ParHier::Local => levels.next(),
            ParHier::Global => levels.last(),
        }?;
        self.note_read(name, at);
        Some((holder, f))
    }

    /// Keeps a read `levels` above this level if it is past [`HSPICE_READ_REACH`](super::HSPICE_READ_REACH)
    #[inline]
    pub(super) fn note_read(&self, name: &str, levels: usize) {
        self.session.note_read(name, levels);
    }

    /// The reads past [`HSPICE_READ_REACH`](super::HSPICE_READ_REACH) so far, by name
    pub fn far_reads(&self) -> Vec<FarRead> {
        self.session.far_reads()
    }
}
