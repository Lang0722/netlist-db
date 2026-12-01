//! How many MOSFETs use each model, counted through the hierarchy without a
//! walk of each copy.

use super::{
    error::SelectError,
    line::SIZES,
    path::{
        Descent, PathLevel, below, condition_error, enter, instance_scope, is_multiplier, lines,
        path_defs, resolve,
    },
    select::Selector,
    walk::log_far_reads,
};
use crate::{
    AST, Subckt,
    ast::{KeyValue, Model},
    eval::{Active, Binding, FarRead, HSPICE_READ_REACH, ParHier, Scope, function_name},
    hierarchy::MAX_HIERARCHY_DEPTH,
    instance::{self, InstanceCtx, MOSFET},
};
use indexmap::IndexSet;
use rustc_hash::{FxHashMap as HashMap, FxHashSet as HashSet};
use std::{cmp::Reverse, iter::once, ptr, rc::Rc};

/// How many MOSFETs of a circuit use each model, counted through the
/// hierarchy: the summary of [`AST::mosfet_models`], for circuits too large
/// to list transistor by transistor (e.g. a 30 MB netlist whose hierarchy
/// holds 300 million MOSFETs). Each subckt instance that differs (by its
/// definition, and the parameters that its contents read) is evaluated
/// once; its counts are multiplied by the number of such instances.
#[derive(Debug, Clone, Default)]
pub struct ModelUsage<'a, 's> {
    /// the MOSFETs of the circuit. This count is too low if `errors` holds an
    /// error for an `X` line or a condition (not for one MOSFET) that hides
    /// MOSFETs, for example [`SelectError::NoSubckt`] for a line whose definition
    /// holds MOSFETs.
    pub mosfets: u64,
    /// each model chosen, and how many MOSFETs use it: the most used first
    pub models: Vec<(&'a Model<'s>, u64)>,
    /// each reason why no model could be chosen, how many MOSFETs it
    /// concerns (for [`SelectError::NoSubckt`], how many `X` lines), and the
    /// path of one of them: the most frequent first
    pub errors: Vec<(SelectError, u64, String)>,
    /// the reads where HSPICE can use a different value
    pub far_reads: Vec<FarRead>,
}

impl<'s> AST<'s> {
    /// How many MOSFETs of the circuit (the top level, and the subckt
    /// instances under it) use each model
    pub fn model_usage(&self) -> ModelUsage<'_, 's> {
        self.usage_from(None)
            .expect("the count of the top level has a start")
    }

    /// [`AST::model_usage`] for an instance of the subckt `name` (defined at
    /// the top level) with its default parameters. `None` if there is no
    /// such subckt.
    pub fn model_usage_of(&self, name: &str) -> Option<ModelUsage<'_, 's>> {
        self.usage_from(Some(name))
    }

    /// The counts from the top level, or from the subckt `subckt`
    fn usage_from(&self, subckt: Option<&str>) -> Option<ModelUsage<'_, 's>> {
        let (usage, far_reads) = self.with_start(subckt, |start| {
            let parhier = start.path[0].scope.parhier();
            let mut usage = Usage::new(self, start.top_branches, parhier, start.def);
            let ctx = match start.def {
                None => LevelCtx {
                    context: 0,
                    visible: 0,
                },
                Some(_) => LevelCtx {
                    context: 1,
                    visible: usage.visible_with(0, start.ast, start.active),
                },
            };
            let counts = usage.level(start.ast, start.active, start.path, ctx);
            usage.finish(&counts)
        })?;
        log_far_reads(&far_reads);
        Some(ModelUsage { far_reads, ..usage })
    }
}

/// What a MOSFET uses: a model (by address), or an error (by number)
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash)]
enum Use {
    Model(usize),
    Error(usize),
}

type Counts = HashMap<Use, u64>;

/// The values passed on an instance line: name, and the bits of the value
/// that name has in the new instance (or the error that computing it gave)
type Passed = Vec<(String, Result<u64, String>)>;

/// The values passed on the instance line `line`, of the new instance `child`
/// (`None` if the line passes nothing); only those of `only`, if given
fn passed_values(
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

/// The parameters that the contents of a subckt read (its own, and those of
/// the instances under it)
#[derive(Debug)]
struct Reads {
    /// every parameter that a level of an instance of it reads from the
    /// instance's own level or above: the values passed on its line that
    /// matter
    all: HashSet<String>,
    /// those read from above the instance's level, in a fixed order
    outside: Vec<String>,
}

/// What the counts of a subckt instance depend on
#[derive(Debug, PartialEq, Eq, Hash)]
enum MemoKey {
    /// A definition whose contents read known parameters: the definitions
    /// its lines can see above it (see [`Usage::visible_below`]), the values
    /// passed that they read, and how the parameters they read from above
    /// are bound there
    Reads(usize, usize, Passed, Vec<Binding>),
    /// Any other (its contents call a function defined with `.param f(x)`, a
    /// bin of an instance above reads parameters, or a subckt instantiates
    /// itself): the values passed, and the context
    Context(usize, Passed, usize),
}

/// The key of `Usage::memo`: what the counts depend on, and the level of an instance
/// that can read past [`HSPICE_READ_REACH`]
type KeptKey = (MemoKey, Option<usize>);

/// The counts that a level adds up, as kept in `Usage::memo`
type Kept = Rc<[(Use, u64)]>;

/// What the counts of a level depend on, besides its parameters
#[derive(Debug, Clone, Copy)]
struct LevelCtx {
    /// the context of the level: see [`Usage::next_context`]
    context: usize,
    /// the number of the definitions that its lines see: see
    /// [`Usage::visible_below`]
    visible: usize,
}

/// A subckt instance that a line enters
#[derive(Debug, Clone, Copy)]
struct Entry<'a, 's> {
    def: &'a Subckt<'s>,
    /// the address of `def`
    addr: usize,
    /// the level of the line: how many subckts are being expanded
    level: usize,
    /// how many levels the instances of `def` held so far (see
    /// [`Usage::heights`])
    height: usize,
}

/// The counting walk of [`AST::model_usage`]
struct Usage<'a, 's> {
    sel: Selector<'a, 's>,
    parhier: ParHier,
    models: HashMap<usize, &'a Model<'s>>,
    /// errors, numbered; with the path of the first MOSFET that had each
    errors: Vec<(SelectError, String)>,
    error_numbers: HashMap<String, usize>,
    /// the counts of the subckt instances evaluated
    memo: HashMap<KeptKey, Kept>,
    /// how many levels the instances of a definition (by address) hold, at most:
    /// their own and those below it. An instance that can read past
    /// [`HSPICE_READ_REACH`] has its level in the key of `memo`, so that each such
    /// level is evaluated and its reads are found.
    heights: HashMap<usize, usize>,
    /// the deepest level that the current walk reached
    deepest: usize,
    /// how often the counts of a definition (by address) were found in, or
    /// missing from, `memo`: (found, missing)
    memo_use: HashMap<usize, (u64, u64)>,
    /// the definitions whose instances are not kept in `memo`: a path can
    /// re-enter them, so that their counts depend on the path (see
    /// [`AST::reentrant_defs`]); or almost each one is different (a value passed
    /// that differs on every instance, read below), so that keeping them would
    /// only take memory
    unkept: HashSet<usize>,
    /// the context of the next level that passes or defines parameters, or
    /// defines models or subckts (a level that does none of these sees the
    /// context above it). A level whose instance repeats one already
    /// evaluated is found in `memo`, so each context evaluated is new.
    next_context: usize,
    /// the numbers of the lists of definitions that hold models or subckts,
    /// on the instance paths seen: by the number of the list above and the
    /// definition (by address)
    visible: HashMap<(usize, usize), usize>,
    /// what the contents of a definition (by address), under a list of
    /// definitions (by number), read (`None`: not known)
    reads: HashMap<(usize, usize), Option<Rc<Reads>>>,
    /// the definitions whose reads are being found
    reading: Vec<usize>,
    descent: Descent<'a, 's>,
}

impl<'a, 's> Usage<'a, 's> {
    /// For the netlist `ast`, whose top level has the active branches `active`
    /// and the rule `parhier`, from the top level or an instance of `start`
    fn new(
        ast: &'a AST<'s>,
        active: &[&'a AST<'s>],
        parhier: ParHier,
        start: Option<&'a Subckt<'s>>,
    ) -> Self {
        Self {
            sel: Selector::new(ast, active),
            parhier,
            models: HashMap::default(),
            errors: Vec::new(),
            error_numbers: HashMap::default(),
            memo: HashMap::default(),
            heights: HashMap::default(),
            deepest: 0,
            memo_use: HashMap::default(),
            unkept: ast
                .reentrant_defs()
                .into_iter()
                .map(|def| ptr::from_ref(def) as usize)
                .collect(),
            next_context: 2,
            visible: HashMap::default(),
            reads: HashMap::default(),
            reading: Vec::new(),
            descent: Descent::new(start),
        }
    }

    fn finish(self, counts: &Counts) -> ModelUsage<'a, 's> {
        let mut usage = ModelUsage {
            mosfets: counts.values().sum(),
            ..Default::default()
        };
        let mut errors: Vec<_> = self.errors.into_iter().map(Some).collect();
        for (&u, &n) in counts {
            match u {
                Use::Model(addr) => usage.models.push((self.models[&addr], n)),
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

    /// What the lines of a level see, as a number: the definitions on its
    /// instance path that hold models or subckts. `visible`: the number of
    /// the level above; `ast`: this level's definition, or a branch active in
    /// it. Two levels with the same number find the same definition for each
    /// name.
    fn visible_below(&mut self, visible: usize, ast: &AST<'_>) -> usize {
        if ast.model.is_empty() && ast.subckt.is_empty() {
            return visible;
        }
        let next = self.visible.len() + 1;
        *self
            .visible
            .entry((visible, ptr::from_ref(ast) as usize))
            .or_insert(next)
    }

    /// [`Usage::visible_below`] for a level with its active branches
    fn visible_with(&mut self, visible: usize, ast: &AST<'_>, active: &Active<'_, '_>) -> usize {
        let mut visible = self.visible_below(visible, ast);
        for branch in &active.branches {
            visible = self.visible_below(visible, branch);
        }
        visible
    }

    /// [`Usage::reads`] for an instance of `def` under the level at the end of
    /// `path`
    fn reads_on_path(
        &mut self,
        def: &'a Subckt<'s>,
        path: &[PathLevel<'_, 'a, 's>],
        visible: usize,
    ) -> Option<Rc<Reads>> {
        let addr = ptr::from_ref(def) as usize;
        if let Some(reads) = self.reads.get(&(addr, visible)) {
            return reads.clone();
        }
        let above: Vec<_> = path_defs(path).collect();
        self.reads(def, &above, visible)
    }

    /// What the contents of `def` read, for an instance of it under a level
    /// with the definitions `on_path` and the number `visible`; `None` if not
    /// known
    fn reads(
        &mut self,
        def: &'a Subckt<'s>,
        on_path: &[&'a AST<'s>],
        visible: usize,
    ) -> Option<Rc<Reads>> {
        let addr = ptr::from_ref(def) as usize;
        if let Some(reads) = self.reads.get(&(addr, visible)) {
            return reads.clone();
        }
        // a subckt that instantiates itself, or too deep a hierarchy
        if self.reading.contains(&addr) || self.reading.len() >= MAX_HIERARCHY_DEPTH {
            return None;
        }
        self.reading.push(addr);
        let reads = self.find_reads(def, on_path, visible).map(Rc::new);
        self.reading.pop();
        self.reads.insert((addr, visible), reads.clone());
        reads
    }

    fn find_reads(
        &mut self,
        def: &'a Subckt<'s>,
        on_path: &[&'a AST<'s>],
        visible: usize,
    ) -> Option<Reads> {
        let mut all = IndexSet::new();
        // (a call of a function makes what is read unknown)
        let definitions = def
            .params
            .iter()
            .chain(&def.ast.param)
            .filter(|kv| function_name(kv.k).is_none());
        for kv in definitions.clone() {
            all.extend(self.sel.names(&kv.v)?.iter().cloned());
        }
        let inner: Vec<_> = on_path.iter().copied().chain(once(&def.ast)).collect();
        let inner_visible = self.visible_below(visible, &def.ast);
        self.lines_read(&def.ast, &inner, inner_visible, &mut all)?;
        let mut outside: Vec<String> = all.iter().cloned().collect();
        if self.parhier == ParHier::Local {
            // the closest definition is used: one of this level hides those
            // above. But a text that reads its own name reads it at the level
            // above, so that name stays a read from outside. A name that is
            // defined twice on the level stays outside when one of its texts
            // reads it: an extra name outside costs only a memo miss.
            let mut here: HashSet<String> = definitions
                .clone()
                .map(|kv| kv.k.to_ascii_lowercase())
                .collect();
            for kv in definitions {
                let k = kv.k.to_ascii_lowercase();
                if self.sel.names(&kv.v)?.contains(&k) {
                    here.remove(&k);
                }
            }
            outside.retain(|n| !here.contains(n));
        }
        Some(Reads {
            all: all.into_iter().collect(),
            outside,
        })
    }

    /// Adds to `all` what the lines of `ast` read, and what its `.if` blocks read
    /// in all their branches (any of them can be active). `None` if not known:
    /// so also for a branch with models or subckts, as what the lines of the
    /// level see then depends on the branch. `inner`: the definitions that the
    /// lines of the level see.
    fn lines_read(
        &mut self,
        ast: &'a AST<'s>,
        inner: &[&'a AST<'s>],
        inner_visible: usize,
        all: &mut IndexSet<String>,
    ) -> Option<()> {
        for inst in &ast.instance {
            match &inst.ctx {
                InstanceCtx::MOSFET(m) => self.mosfet_reads(m, inner, all)?,
                InstanceCtx::Subckt(x) => {
                    for kv in &x.params {
                        all.extend(self.sel.names(&kv.v)?.iter().cloned());
                    }
                    if let Some(child) = resolve(x.cktname, inner.iter().copied()) {
                        let reads = self.reads(child, inner, inner_visible)?;
                        all.extend(reads.outside.iter().cloned());
                    }
                }
                _ => {}
            }
        }
        for block in &ast.cond {
            for branch in &block.branches {
                let inside = &branch.ast;
                if !inside.model.is_empty() || !inside.subckt.is_empty() {
                    return None;
                }
                if let Some(cond) = &branch.cond {
                    all.extend(self.sel.text_names(cond)?.iter().cloned());
                }
                for kv in inside
                    .param
                    .iter()
                    .filter(|kv| function_name(kv.k).is_none())
                {
                    all.extend(self.sel.names(&kv.v)?.iter().cloned());
                }
                self.lines_read(inside, inner, inner_visible, all)?;
            }
        }
        Some(())
    }

    /// Adds to `all` what the MOSFET line `m` reads, at a level whose lines see
    /// the definitions `inner`. `None` if not known.
    fn mosfet_reads(
        &mut self,
        m: &MOSFET<'_>,
        inner: &[&'a AST<'s>],
        all: &mut IndexSet<String>,
    ) -> Option<()> {
        for kv in &m.params {
            if SIZES.iter().any(|k| kv.k.eq_ignore_ascii_case(k)) {
                all.extend(self.sel.names(&kv.v)?.iter().cloned());
            }
        }
        let line = self.sel.read_line(m, inner.iter().copied());
        for v in line.values() {
            all.extend(self.sel.names(&v)?.iter().cloned());
        }
        // the ranges of the bins it may use, read where each is defined: those
        // of the top level read the top level's parameters (the same
        // everywhere), those of this subckt its own; those of an instance above
        // it the parameters of that instance, which are not followed: unknown
        let name = line.name().to_ascii_lowercase();
        let last = inner.len() - 1;
        for (depth, &level) in inner.iter().enumerate().skip(1) {
            let index = self.sel.index(level);
            for bin in index.bins.get(&name).into_iter().flatten() {
                let names = self.sel.limit_names(bin.model)?;
                if depth < last && !names.is_empty() {
                    return None;
                }
                all.extend(names.iter().cloned());
            }
        }
        Some(())
    }

    /// The counts of the instances of `ast`; `active` what its `.if` blocks
    /// give, `path` its instance path (itself last), and `ctx` what else its
    /// counts depend on
    fn level(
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
                let addr = ptr::from_ref(s.model) as usize;
                self.models.entry(addr).or_insert(s.model);
                Use::Model(addr)
            }
            Err(e) => Use::Error(self.error_number(e, name)),
        }
    }

    /// Adds to `counts` those of the line `x`, named `name`, of the level at the
    /// end of `path`: from `memo` if an instance like it was counted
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
        let addr = ptr::from_ref(def) as usize;
        let entry = Entry {
            def,
            addr,
            level: self.descent.expanding().len(),
            height: self.heights.get(&addr).copied().unwrap_or(0),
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
            && let Some(c) = self.memo.get(key)
        {
            add(counts, c);
            self.memo_use.entry(addr).or_default().0 += 1;
            self.deepest = self.deepest.max(entry.level + entry.height);
            return;
        }
        let c = self.expand(name, entry, x, child, path, ctx);
        add(counts, &c);
        if let Some(key) = key {
            self.keep(addr, key, c);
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
        if self.unkept.contains(&entry.addr) {
            return None;
        }
        let scope = path.last().expect("the top level at least").scope;
        Some(match self.reads_on_path(entry.def, path, ctx.visible) {
            Some(reads) => MemoKey::Reads(
                entry.addr,
                ctx.visible,
                passed_values(child, &x.params, Some(&reads.all)),
                reads.outside.iter().map(|n| scope.binding(n)).collect(),
            ),
            None => MemoKey::Context(
                entry.addr,
                passed_values(child, &x.params, None),
                ctx.context,
            ),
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
        let binds = !x.params.is_empty()
            || !def.params.is_empty()
            || !def.ast.param.is_empty()
            || !def.ast.param_func.is_empty()
            || !def.ast.model.is_empty()
            || !def.ast.subckt.is_empty()
            || !def.ast.cond.is_empty();
        let context = if binds {
            self.next_context += 1;
            self.next_context
        } else {
            ctx.context
        };
        let scope = path.last().expect("the top level at least").scope;
        let (child, active) = child.unwrap_or_else(|| instance_scope(scope, def, &[]));
        let visible = self.visible_with(ctx.visible, &def.ast, &active);
        let inner = below(path, PathLevel::new(&child, &def.ast, &active));
        self.descent.enter(name, def);
        let deepest_before = core::mem::replace(&mut self.deepest, entry.level + 1);
        let c = self.level(&def.ast, &active, &inner, LevelCtx { context, visible });
        if self.deepest - entry.level > entry.height {
            self.heights.insert(entry.addr, self.deepest - entry.level);
        }
        self.deepest = self.deepest.max(deepest_before);
        self.descent.leave();
        c.into_iter().collect()
    }

    /// Keeps the counts `c` of an instance of the definition `addr`, unless
    /// its instances seldom repeat
    fn keep(&mut self, addr: usize, key: KeptKey, c: Kept) {
        /// instances of a definition evaluated before judging how often
        /// they repeat
        const TRIAL: u64 = 4096;
        /// how many entries `memo` holds at most (it is emptied then)
        const MAX_ENTRIES: usize = 1 << 22;
        let (found, missing) = self.memo_use.entry(addr).or_default();
        *missing += 1;
        if *missing >= TRIAL && *found * 16 < *missing {
            self.unkept.insert(addr);
            return;
        }
        if self.memo.len() >= MAX_ENTRIES {
            self.memo.clear();
        }
        self.memo.insert(key, c);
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
