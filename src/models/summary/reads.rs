//! What the contents of a subckt read: the parameters that the key of an
//! instance of it holds (see `MemoKey::Reads`), found without evaluating.

use super::memo::{ListNumber, Visible};
use crate::{
    AST, Subckt,
    eval::{Identity, ParHier, function_name},
    hierarchy::MAX_HIERARCHY_DEPTH,
    instance::{InstanceCtx, MOSFET},
    models::{
        line::SIZES,
        path::{PathLevel, path_defs, resolve},
        select::Selector,
    },
};
use indexmap::IndexSet;
use rustc_hash::{FxHashMap as HashMap, FxHashSet as HashSet};
use std::{iter::once, rc::Rc};

/// The parameters that the contents of a subckt read (its own, and those of
/// the instances under it)
#[derive(Debug)]
pub(super) struct Reads {
    /// every parameter that a level of an instance of it reads from the
    /// instance's own level or above: the values passed on its line that
    /// matter
    pub(super) all: HashSet<String>,
    /// those read from above the instance's level, in a fixed order
    pub(super) outside: Vec<String>,
}

/// Finds and keeps what the contents of each definition read
pub(super) struct ReadFinder {
    parhier: ParHier,
    /// what the contents of a definition, under a list of definitions, read
    /// (`None`: not known)
    found: HashMap<(Identity, ListNumber), Option<Rc<Reads>>>,
    /// the definitions whose reads are being found
    reading: Vec<Identity>,
}

impl ReadFinder {
    /// For a netlist under the rule `parhier`
    pub(super) fn new(parhier: ParHier) -> Self {
        Self {
            parhier,
            found: HashMap::default(),
            reading: Vec::new(),
        }
    }

    /// [`ReadFinder::reads`] for an instance of `def` under the level at the
    /// end of `path`, whose lines see the list `list`
    pub(super) fn reads_on_path<'a, 's>(
        &mut self,
        sel: &mut Selector<'a, 's>,
        visible: &mut Visible,
        def: &'a Subckt<'s>,
        path: &[PathLevel<'_, 'a, 's>],
        list: ListNumber,
    ) -> Option<Rc<Reads>> {
        if let Some(reads) = self.found.get(&(Identity::of(def), list)) {
            return reads.clone();
        }
        let above: Vec<_> = path_defs(path).collect();
        self.reads(sel, visible, def, &above, list)
    }

    /// What the contents of `def` read, for an instance of it under a level
    /// with the definitions `on_path` and the list `list`; `None` if not
    /// known
    fn reads<'a, 's>(
        &mut self,
        sel: &mut Selector<'a, 's>,
        visible: &mut Visible,
        def: &'a Subckt<'s>,
        on_path: &[&'a AST<'s>],
        list: ListNumber,
    ) -> Option<Rc<Reads>> {
        let id = Identity::of(def);
        if let Some(reads) = self.found.get(&(id, list)) {
            return reads.clone();
        }
        // a subckt that instantiates itself, or too deep a hierarchy
        if self.reading.contains(&id) || self.reading.len() >= MAX_HIERARCHY_DEPTH {
            return None;
        }
        self.reading.push(id);
        let reads = self
            .find_reads(sel, visible, def, on_path, list)
            .map(Rc::new);
        self.reading.pop();
        self.found.insert((id, list), reads.clone());
        reads
    }

    fn find_reads<'a, 's>(
        &mut self,
        sel: &mut Selector<'a, 's>,
        visible: &mut Visible,
        def: &'a Subckt<'s>,
        on_path: &[&'a AST<'s>],
        list: ListNumber,
    ) -> Option<Reads> {
        let mut all = IndexSet::new();
        // (a call of a function makes what is read unknown)
        let definitions = def
            .params
            .iter()
            .chain(&def.ast.param)
            .filter(|kv| function_name(kv.k).is_none());
        for kv in definitions.clone() {
            all.extend(sel.names(&kv.v)?.iter().cloned());
        }
        let inner: Vec<_> = on_path.iter().copied().chain(once(&def.ast)).collect();
        let inner_list = visible.below(list, &def.ast);
        self.lines_read(sel, visible, &def.ast, &inner, inner_list, &mut all)?;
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
                if sel.names(&kv.v)?.contains(&k) {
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
    /// lines of the level see, and `inner_list` their number.
    fn lines_read<'a, 's>(
        &mut self,
        sel: &mut Selector<'a, 's>,
        visible: &mut Visible,
        ast: &'a AST<'s>,
        inner: &[&'a AST<'s>],
        inner_list: ListNumber,
        all: &mut IndexSet<String>,
    ) -> Option<()> {
        for inst in &ast.instance {
            match &inst.ctx {
                InstanceCtx::MOSFET(m) => mosfet_reads(sel, m, inner, all)?,
                InstanceCtx::Subckt(x) => {
                    for kv in &x.params {
                        all.extend(sel.names(&kv.v)?.iter().cloned());
                    }
                    if let Some(child) = resolve(x.cktname, inner.iter().copied()) {
                        let reads = self.reads(sel, visible, child, inner, inner_list)?;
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
                    all.extend(sel.text_names(cond)?.iter().cloned());
                }
                for kv in inside
                    .param
                    .iter()
                    .filter(|kv| function_name(kv.k).is_none())
                {
                    all.extend(sel.names(&kv.v)?.iter().cloned());
                }
                self.lines_read(sel, visible, inside, inner, inner_list, all)?;
            }
        }
        Some(())
    }
}

/// Adds to `all` what the MOSFET line `m` reads, at a level whose lines see
/// the definitions `inner`. `None` if not known.
fn mosfet_reads<'a, 's>(
    sel: &mut Selector<'a, 's>,
    m: &MOSFET<'_>,
    inner: &[&'a AST<'s>],
    all: &mut IndexSet<String>,
) -> Option<()> {
    for kv in &m.params {
        if SIZES.iter().any(|k| kv.k.eq_ignore_ascii_case(k)) {
            all.extend(sel.names(&kv.v)?.iter().cloned());
        }
    }
    let line = sel.read_line(m, inner.iter().copied());
    for v in line.values() {
        all.extend(sel.names(&v)?.iter().cloned());
    }
    // the ranges of the bins it may use, read where each is defined: those
    // of the top level read the top level's parameters (the same
    // everywhere), those of this subckt its own; those of an instance above
    // it the parameters of that instance, which are not followed: unknown
    let name = line.name().to_ascii_lowercase();
    let last = inner.len() - 1;
    for (depth, &level) in inner.iter().enumerate().skip(1) {
        let index = sel.index(level);
        for bin in index.bins.get(&name).into_iter().flatten() {
            let names = sel.limit_names(bin.model)?;
            if depth < last && !names.is_empty() {
                return None;
            }
            all.extend(names.iter().cloned());
        }
    }
    Some(())
}
