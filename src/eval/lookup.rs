//! Which level's binding of a name is used: the `.option parhier` rule, for
//! parameters and for functions, and the reads that HSPICE would not make.

use super::scope::{Func, Scope};
use core::fmt;

/// Which level is used for a parameter bound at several levels of the
/// hierarchy (`.option parhier`). A level binds a name with a value passed on
/// its instance line (`X1 a b inv w=2u`), a `.param` statement or a `.subckt`
/// default value.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Default)]
pub enum ParHier {
    /// The level closest to the top: e.g. a top-level `.param w` wins over a
    /// `.subckt` default and over a value passed on an instance line
    /// (HSPICE's default)
    #[default]
    Global,
    /// The level closest to the element
    Local,
}

/// How many levels above the reader HSPICE finds a parameter or a function, in both
/// `parhier` modes (decks `*_read_*`, `*_mid_*`, `*_fun_*`, `g_top_*`, `g_self_*`)
pub const HSPICE_READ_REACH: usize = 31;

/// A read of a definition past [`HSPICE_READ_REACH`]. HSPICE does not use that
/// definition: it stops, or under `parhier=global` it takes a nearer value with no
/// message. So the value here can differ from the value that HSPICE simulates.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FarRead {
    /// the parameter or function, in lowercase
    pub name: String,
    /// how many levels the definition is above the reader, at most
    pub levels: usize,
}

impl fmt::Display for FarRead {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(
            f,
            "`{}` is defined {} levels above a line that reads it. HSPICE reads at most \
             {HSPICE_READ_REACH} levels above: it stops, or it takes a nearer value with no \
             message. So HSPICE can use a different value here",
            self.name, self.levels
        )
    }
}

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

    /// Keeps a read `levels` above this level if it is past [`HSPICE_READ_REACH`]
    #[inline]
    pub(super) fn note_read(&self, name: &str, levels: usize) {
        self.session.note_read(name, levels);
    }

    /// The reads past [`HSPICE_READ_REACH`] so far, by name
    pub fn far_reads(&self) -> Vec<FarRead> {
        self.session.far_reads()
    }
}
