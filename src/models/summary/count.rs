//! The counting walk of [`AST::model_usage`]: down the instance hierarchy,
//! with each subckt instance looked up in the memo before it is expanded.

use super::{
    ModelUsage,
    memo::{
        Context, Contexts, Kept, ListNumber, Memo, MemoKey, Visible, has_own_context, passed_values,
    },
    reads::ReadFinder,
};
use crate::{
    AST, Subckt,
    ast::Model,
    eval::{Active, HSPICE_READ_REACH, Identity, ParHier, Scope},
    instance::{self, InstanceCtx, MOSFET},
    models::{
        error::SelectError,
        path::{Descent, PathLevel, below, condition_error, enter, instance_scope, lines},
        select::Selector,
    },
};
use rustc_hash::FxHashMap as HashMap;
use std::cmp::Reverse;

/// What a MOSFET uses: a model, or an error (by number)
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
pub(super) enum Use {
    Model(Identity),
    Error(usize),
}

/// How many MOSFETs use each [`Use`]
pub(super) type Counts = HashMap<Use, u64>;

/// What the counts of a level depend on, besides its parameters
#[derive(Debug, Clone, Copy)]
pub(super) struct LevelCtx {
    /// the context of the level
    pub(super) context: Context,
    /// the list of the definitions that its lines see
    pub(super) list: ListNumber,
}

/// A subckt instance that a line enters
#[derive(Debug, Clone, Copy)]
struct Entry<'a, 's> {
    def: &'a Subckt<'s>,
    /// the identity of `def`
    id: Identity,
    /// the level of the line: how many subckts are being expanded
    level: usize,
    /// how many levels the instances of `def` held so far (see [`Heights`])
    height: usize,
}

/// How many levels the instances of each definition hold, at most: their own
/// and those below it. An instance that can read past [`HSPICE_READ_REACH`]
/// (its level and its height reach past it) has its level in the key of the
/// memo, so that each such level is evaluated and its reads are found.
#[derive(Debug, Default)]
struct Heights {
    of_def: HashMap<Identity, usize>,
    /// the deepest level that the current walk reached
    deepest: usize,
}

/// The counting walk
pub(super) struct Usage<'a, 's> {
    sel: Selector<'a, 's>,
    models: HashMap<Identity, &'a Model<'s>>,
    /// errors, numbered; with the path of the first MOSFET that had each
    errors: Vec<(SelectError, String)>,
    /// the numbers of the errors, by their text: two errors that read the same
    /// are one row (`SelectError` holds numbers, which have no `Eq`, and two
    /// sizes that print the same are the same row of the listing)
    error_numbers: HashMap<String, usize>,
    memo: Memo,
    heights: Heights,
    contexts: Contexts,
    visible: Visible,
    reads: ReadFinder,
    descent: Descent<'a, 's>,
}

impl<'a, 's> Usage<'a, 's> {
    /// For the netlist `ast`, whose top level has the active branches `active`
    /// and the rule `parhier`, from the top level or an instance of `start`
    pub(super) fn new(
        ast: &'a AST<'s>,
        active: &[&'a AST<'s>],
        parhier: ParHier,
        start: Option<&'a Subckt<'s>>,
    ) -> Self {
        Self {
            sel: Selector::new(ast, active),
            models: HashMap::default(),
            errors: Vec::new(),
            error_numbers: HashMap::default(),
            memo: Memo::new(ast.reentrant_defs()),
            heights: Heights::default(),
            contexts: Contexts::default(),
            visible: Visible::default(),
            reads: ReadFinder::new(parhier),
            descent: Descent::new(start),
        }
    }

    /// What the counts of the level where the walk starts depend on: the top
    /// level, or the instance of a subckt `def` (`ast`, whose `.if` blocks give
    /// `active`)
    pub(super) fn start_ctx(
        &mut self,
        def: Option<&Subckt<'_>>,
        ast: &AST<'_>,
        active: &Active<'_, '_>,
    ) -> LevelCtx {
        match def {
            None => LevelCtx {
                context: Context::TOP,
                list: ListNumber::TOP,
            },
            Some(_) => LevelCtx {
                context: Context::START,
                list: self.visible.with_branches(ListNumber::TOP, ast, active),
            },
        }
    }

    /// The result, from the counts of the level where the walk started
    pub(super) fn finish(self, counts: &Counts) -> ModelUsage<'a, 's> {
        let mut usage = ModelUsage {
            mosfets: counts.values().sum(),
            ..Default::default()
        };
        let mut errors: Vec<_> = self.errors.into_iter().map(Some).collect();
        for (&u, &n) in counts {
            match u {
                Use::Model(id) => usage.models.push((self.models[&id], n)),
                Use::Error(number) => {
                    let (e, path) = errors[number].take().expect("each error is counted once");
                    if !e.is_mosfet() {
                        usage.mosfets -= n;
                    }
                    usage.errors.push((e, n, path));
                }
            }
        }
        usage
            .models
            .sort_by(|a, b| b.1.cmp(&a.1).then_with(|| a.0.name.cmp(b.0.name)));
        usage
            .errors
            .sort_by_cached_key(|(e, n, path)| (Reverse(*n), path.clone(), e.to_string()));
        usage
    }

    /// The counts of the instances of `ast`; `active` what its `.if` blocks
    /// give, `path` its instance path (itself last), and `ctx` what else its
    /// counts depend on
    pub(super) fn level(
        &mut self,
        ast: &'a AST<'s>,
        active: &Active<'a, 's>,
        path: &[PathLevel<'_, 'a, 's>],
        ctx: LevelCtx,
    ) -> Counts {
        let mut counts = Counts::default();
        for e in &active.errors {
            let used = Use::Error(self.error_number(condition_error(e), e.block.line.name));
            *counts.entry(used).or_default() += 1;
        }
        for inst in lines(ast, active) {
            match &inst.ctx {
                InstanceCtx::MOSFET(m) => {
                    let used = self.mosfet_use(m, inst.name, path);
                    *counts.entry(used).or_default() += 1;
                }
                InstanceCtx::Subckt(x) => self.subckt(inst.name, x, path, ctx, &mut counts),
                _ => {}
            }
        }
        counts
    }

    /// What the MOSFET line `m`, named `name`, at the end of `path` uses
    fn mosfet_use(&mut self, m: &MOSFET<'_>, name: &str, path: &[PathLevel<'_, 'a, 's>]) -> Use {
        match self.sel.select(m, path) {
            Ok(s) => {
                let id = Identity::of(s.model);
                self.models.entry(id).or_insert(s.model);
                Use::Model(id)
            }
            Err(e) => Use::Error(self.error_number(e, name)),
        }
    }

    /// Adds to `counts` those of the line `x`, named `name`, of the level at the
    /// end of `path`: from the memo if an instance like it was counted
    fn subckt(
        &mut self,
        name: &'a str,
        x: &instance::Subckt<'_>,
        path: &[PathLevel<'_, 'a, 's>],
        ctx: LevelCtx,
        counts: &mut Counts,
    ) {
        let def = match enter(x, path, self.descent.expanding()) {
            Ok(def) => def,
            Err(e) => {
                let used = Use::Error(self.error_number(e, name));
                *counts.entry(used).or_default() += 1;
                return;
            }
        };
        let id = Identity::of(def);
        let entry = Entry {
            def,
            id,
            level: self.descent.expanding().len(),
            height: self.heights.of_def.get(&id).copied().unwrap_or(0),
        };
        let far = (entry.level + entry.height > HSPICE_READ_REACH).then_some(entry.level);
        // (a line that passes nothing needs no new instance to look in the memo)
        let scope = path.last().expect("the top level at least").scope;
        let child = (!x.params.is_empty() || !def.ast.cond.is_empty())
            .then(|| instance_scope(scope, def, &x.params));
        let key = self
            .memo_key(entry, x, child.as_ref().map(|c| &c.0), path, ctx)
            .map(|key| (key, far));
        if let Some(key) = &key
            && let Some(c) = self.memo.find(id, key)
        {
            add(counts, &c);
            self.heights.deepest = self.heights.deepest.max(entry.level + entry.height);
            return;
        }
        let c = self.expand(name, entry, x, child, path, ctx);
        add(counts, &c);
        if let Some(key) = key {
            self.memo.keep(id, key, c);
        }
    }

    /// What the counts of `entry` depend on, for the line `x` with the new
    /// instance `child` (`None` if the line passes nothing); `None` if its
    /// instances are not kept
    fn memo_key(
        &mut self,
        entry: Entry<'a, 's>,
        x: &instance::Subckt<'_>,
        child: Option<&Scope<'_>>,
        path: &[PathLevel<'_, 'a, 's>],
        ctx: LevelCtx,
    ) -> Option<MemoKey> {
        if !self.memo.keeps(entry.id) {
            return None;
        }
        let scope = path.last().expect("the top level at least").scope;
        let reads =
            self.reads
                .reads_on_path(&mut self.sel, &mut self.visible, entry.def, path, ctx.list);
        Some(match reads {
            Some(reads) => MemoKey::Reads(
                entry.id,
                ctx.list,
                passed_values(child, &x.params, Some(&reads.all)),
                reads.outside.iter().map(|n| scope.binding(n)).collect(),
            ),
            None => MemoKey::Context(entry.id, passed_values(child, &x.params, None), ctx.context),
        })
    }

    /// The counts of the instance `entry` that the line `x`, named `name`,
    /// makes, with the new instance `child` if one was made
    fn expand<'p>(
        &mut self,
        name: &'a str,
        entry: Entry<'a, 's>,
        x: &instance::Subckt<'_>,
        child: Option<(Scope<'p>, Active<'a, 's>)>,
        path: &[PathLevel<'p, 'a, 's>],
        ctx: LevelCtx,
    ) -> Kept {
        let def = entry.def;
        let context = if has_own_context(x, def) {
            self.contexts.new_context()
        } else {
            ctx.context
        };
        let scope = path.last().expect("the top level at least").scope;
        let (child, active) = child.unwrap_or_else(|| instance_scope(scope, def, &[]));
        let list = self.visible.with_branches(ctx.list, &def.ast, &active);
        let inner = below(path, PathLevel::new(&child, &def.ast, &active));
        self.descent.enter(name, def);
        let deepest_before = core::mem::replace(&mut self.heights.deepest, entry.level + 1);
        let c = self.level(&def.ast, &active, &inner, LevelCtx { context, list });
        let heights = &mut self.heights;
        if heights.deepest - entry.level > entry.height {
            heights
                .of_def
                .insert(entry.id, heights.deepest - entry.level);
        }
        heights.deepest = heights.deepest.max(deepest_before);
        self.descent.leave();
        c.into_iter().collect()
    }

    /// The number of the error `e`, met at the instance `name` of the
    /// current level
    fn error_number(&mut self, e: SelectError, name: &str) -> usize {
        let text = e.to_string();
        if let Some(&n) = self.error_numbers.get(&text) {
            return n;
        }
        let n = self.errors.len();
        let path = self.descent.path_of(name);
        self.errors.push((e, path));
        self.error_numbers.insert(text, n);
        n
    }
}

fn add(counts: &mut Counts, more: &[(Use, u64)]) {
    for &(u, n) in more {
        *counts.entry(u).or_default() += n;
    }
}
