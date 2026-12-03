//! The memo of the counting walk: the key of a subckt instance (what its
//! counts depend on), the numbers that the key uses for the definitions seen
//! and for the context, and which counts are kept.

use crate::{
    AST, Subckt,
    ast::KeyValue,
    eval::{Active, Binding, Identity, Scope},
    instance,
    models::path::is_multiplier,
};
use rustc_hash::{FxHashMap as HashMap, FxHashSet as HashSet};
use std::rc::Rc;

/// The values passed on an instance line: name, and the bits of the value
/// that name has in the new instance, or the error that computing it gave, by
/// its text (as in [`Binding`])
pub(super) type Passed = Vec<(String, Result<u64, String>)>;

/// The values passed on the instance line `line`, of the new instance `child`
/// (`None` if the line passes nothing); only those of `only`, if given
pub(super) fn passed_values(
    child: Option<&Scope<'_>>,
    line: &[KeyValue<'_>],
    only: Option<&HashSet<String>>,
) -> Passed {
    let Some(child) = child else {
        return Passed::new();
    };
    line.iter()
        .filter(|kv| !is_multiplier(kv))
        .map(|kv| kv.k.to_ascii_lowercase())
        .filter(|k| only.is_none_or(|only| only.contains(k)))
        .map(|k| {
            let v = child.get(&k).map(f64::to_bits).map_err(|e| e.to_string());
            (k, v)
        })
        .collect()
}

/// The number of a list of definitions that hold models or subckts: those that
/// the lines of a level see, on its instance path (see [`Visible`])
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) struct ListNumber(usize);

impl ListNumber {
    /// The list of the top level (with its active branches), the same for
    /// every path
    pub(super) const TOP: Self = Self(0);
}

/// The numbers of the lists of definitions seen on the instance paths walked:
/// two levels with the same number find the same definition for each model
/// and subckt name
#[derive(Debug, Default)]
pub(super) struct Visible {
    /// by the number of the list above and the definition added to it
    numbers: HashMap<(ListNumber, Identity), ListNumber>,
}

impl Visible {
    /// The list that the lines of a level see: `above`, the list of the level
    /// above, and `ast`, this level's definition or a branch active in it. A
    /// definition with no models and no subckts adds nothing.
    pub(super) fn below(&mut self, above: ListNumber, ast: &AST<'_>) -> ListNumber {
        if ast.model.is_empty() && ast.subckt.is_empty() {
            return above;
        }
        let next = ListNumber(self.numbers.len() + 1);
        *self
            .numbers
            .entry((above, Identity::of(ast)))
            .or_insert(next)
    }

    /// [`Visible::below`] for a level with its active branches
    pub(super) fn with_branches(
        &mut self,
        above: ListNumber,
        ast: &AST<'_>,
        active: &Active<'_, '_>,
    ) -> ListNumber {
        let mut list = self.below(above, ast);
        for branch in &active.branches {
            list = self.below(list, branch);
        }
        list
    }
}

/// The context of a level: the nearest level at or above it that has one of
/// its own (see [`has_own_context`]). Each instance that has one gets a new
/// context, so two levels with the same context are under the same instance of
/// that level, and see the same parameters and definitions from above.
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) struct Context(usize);

impl Context {
    /// The top level
    pub(super) const TOP: Self = Self(0);
    /// The instance where a walk from a subckt starts (`model_usage_of`)
    pub(super) const START: Self = Self(1);
}

/// Hands out the contexts of the instances that have their own
#[derive(Debug)]
pub(super) struct Contexts {
    next: usize,
}

impl Default for Contexts {
    fn default() -> Self {
        Self { next: 2 }
    }
}

impl Contexts {
    /// A context that no level had so far
    pub(super) fn new_context(&mut self) -> Context {
        let context = Context(self.next);
        self.next += 1;
        context
    }
}

/// Whether the instance of `def` that the line `x` makes has a context of its
/// own: the line passes values, or the definition binds parameters (defaults,
/// `.param`), defines functions, models or subckts, or has `.if` blocks. An
/// instance that does none of these changes nothing for the levels below it:
/// they see what its level above sees.
pub(super) fn has_own_context(x: &instance::Subckt<'_>, def: &Subckt<'_>) -> bool {
    !x.params.is_empty()
        || !def.params.is_empty()
        || !def.ast.param.is_empty()
        || !def.ast.param_func.is_empty()
        || !def.ast.model.is_empty()
        || !def.ast.subckt.is_empty()
        || !def.ast.cond.is_empty()
}

/// What the counts of a subckt instance depend on (the argument is in the
/// module doc of `summary`)
#[derive(Debug, PartialEq, Eq, Hash)]
pub(super) enum MemoKey {
    /// A definition whose contents read known parameters: the definitions
    /// its lines can see above it, the values passed that they read, and how
    /// the parameters they read from above are bound there
    Reads(Identity, ListNumber, Passed, Vec<Binding>),
    /// Any other (its contents call a function defined with `.param f(x)`, a
    /// bin of an instance above reads parameters, a branch defines models or
    /// subckts, or a subckt instantiates itself): all the values passed, and
    /// the context of the line's level
    Context(Identity, Passed, Context),
}

/// The key of the memo: what the counts depend on, and the level of an
/// instance that can read past
/// [`HSPICE_READ_REACH`](crate::eval::HSPICE_READ_REACH) (`None` for the others)
pub(super) type KeptKey = (MemoKey, Option<usize>);

/// What a MOSFET uses: a model, or an error (by number)
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) enum Use {
    Model(Identity),
    Error(usize),
}

/// The counts that a level adds up, as kept in the memo
pub(super) type Kept = Rc<[(Use, u64)]>;

/// Instances of a definition evaluated before judging how often they repeat
const TRIAL: u64 = 4096;

/// A definition whose instances are found in the memo less than once for this
/// many missing ones, after [`TRIAL`] missing, is not kept any more
const FOUND_ONE_IN: u64 = 16;

/// How many entries the memo holds at most (it is emptied then)
const MAX_ENTRIES: usize = 1 << 22;

/// The counts of the subckt instances evaluated, by [`KeptKey`]
pub(super) struct Memo {
    entries: HashMap<KeptKey, Kept>,
    /// how often the counts of a definition were found in, or missing from,
    /// `entries`: (found, missing)
    uses: HashMap<Identity, (u64, u64)>,
    /// the definitions whose instances are not kept: a path can re-enter them,
    /// so that their counts depend on the path (see `AST::reentrant_defs`); or
    /// almost each one is different (a value passed that differs on every
    /// instance, read below), so that keeping them would only take memory
    unkept: HashSet<Identity>,
}

impl Memo {
    /// A memo that never keeps the instances of `reentrant`
    pub(super) fn new<'a, 's: 'a>(reentrant: impl IntoIterator<Item = &'a Subckt<'s>>) -> Self {
        Self {
            entries: HashMap::default(),
            uses: HashMap::default(),
            unkept: reentrant.into_iter().map(Identity::of).collect(),
        }
    }

    /// Whether the instances of the definition `def` are kept
    pub(super) fn keeps(&self, def: Identity) -> bool {
        !self.unkept.contains(&def)
    }

    /// The counts kept for `key`, an instance of the definition `def`
    pub(super) fn find(&mut self, def: Identity, key: &KeptKey) -> Option<Kept> {
        let found = self.entries.get(key)?.clone();
        self.uses.entry(def).or_default().0 += 1;
        Some(found)
    }

    /// Keeps the counts `c` of an instance of the definition `def`, unless its
    /// instances seldom repeat
    pub(super) fn keep(&mut self, def: Identity, key: KeptKey, c: Kept) {
        let (found, missing) = self.uses.entry(def).or_default();
        *missing += 1;
        if *missing >= TRIAL && *found * FOUND_ONE_IN < *missing {
            self.unkept.insert(def);
            return;
        }
        if self.entries.len() >= MAX_ENTRIES {
            self.entries.clear();
        }
        self.entries.insert(key, c);
    }
}
