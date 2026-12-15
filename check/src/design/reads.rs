//! The parameters that a subckt reads, in its own lines and in the lines
//! of the subckts below it: two instances that find the same value for
//! each of them have the same lines with the same values, so they are one
//! cell.
use netlist_db::{
    AST, Subckt,
    ast::{KeyValue, Value},
    instance::{Instance, InstanceCtx},
};
use rustc_hash::{FxHashMap, FxHashSet};
use std::{collections::BTreeSet, rc::Rc};

/// The names that the instances of a subckt read: more names than it
/// reads do no harm. `None` when a line calls a function of the netlist
/// (`.param f(x)=...`): what a function reads depends on the levels above.
pub(super) type Names = Option<Rc<BTreeSet<String>>>;

pub(super) struct Reads<'a, 's> {
    /// Every subckt of the netlist with a name, lowercase
    by_name: FxHashMap<String, Vec<&'a Subckt<'s>>>,
    /// The functions that the netlist defines, lowercase
    functions: FxHashSet<String>,
    known: FxHashMap<*const Subckt<'s>, Names>,
}

impl<'a, 's> Reads<'a, 's> {
    pub(super) fn new(top: &'a AST<'s>) -> Self {
        let mut reads = Reads {
            by_name: FxHashMap::default(),
            functions: FxHashSet::default(),
            known: FxHashMap::default(),
        };
        reads.index(top);
        reads
    }

    /// Notes the subckts and the functions of `ast`, and of all in it.
    fn index(&mut self, ast: &'a AST<'s>) {
        let function = |key: &str| Some(key.split_once('(')?.0.trim().to_ascii_lowercase());
        self.functions
            .extend(ast.param.iter().filter_map(|kv| function(kv.k)));
        self.functions
            .extend(ast.param_func.iter().map(|f| f.name.to_ascii_lowercase()));
        for (name, def) in &ast.subckt {
            self.by_name.entry(name.clone()).or_default().push(def);
            self.functions
                .extend(def.params.iter().filter_map(|kv| function(kv.k)));
            self.index(&def.ast);
        }
        for branch in ast.cond.iter().flat_map(|block| &block.branches) {
            self.index(&branch.ast);
        }
    }

    /// The names that the instances of `def` read.
    pub(super) fn of(&mut self, def: &'a Subckt<'s>) -> Names {
        if let Some(names) = self.known.get(&(def as *const _)) {
            return names.clone();
        }
        // (a subckt that calls itself: HSPICE rejects it, and the walk
        // does not enter it)
        self.known.insert(def, Some(Rc::default()));
        let mut names = BTreeSet::new();
        let values = def.params.iter().map(|kv| &kv.v);
        let whole = self.texts(values, &mut names) && self.level(&def.ast, &mut names);
        let names = whole.then(|| Rc::new(names));
        self.known.insert(def, names.clone());
        names
    }

    /// Adds the names of the statements of `ast`. False when one calls a
    /// function.
    fn level(&mut self, ast: &'a AST<'s>, names: &mut BTreeSet<String>) -> bool {
        let params = ast.param.iter().map(|kv| &kv.v);
        let bodies = ast.param_func.iter().map(|f| f.body);
        let mut whole =
            self.texts(params, names) && bodies.into_iter().all(|b| self.text(b, names));
        for line in &ast.instance {
            whole = whole && self.texts(values_of(line).into_iter(), names);
            if let InstanceCtx::Subckt(x) = &line.ctx {
                let called = self.by_name.get(&x.cktname.to_lowercase()).cloned();
                for def in called.unwrap_or_default() {
                    match self.of(def) {
                        Some(below) => names.extend(below.iter().cloned()),
                        None => whole = false,
                    }
                }
            }
        }
        for branch in ast.cond.iter().flat_map(|block| &block.branches) {
            whole = whole
                && branch.cond.is_none_or(|cond| self.text(cond, names))
                && self.level(&branch.ast, names);
        }
        whole
    }

    fn texts<'v, 't: 'v>(
        &self,
        mut values: impl Iterator<Item = &'v Value<'t>>,
        names: &mut BTreeSet<String>,
    ) -> bool {
        values.all(|value| match value {
            Value::Num(_) => true,
            Value::Expr(text) => self.text(text, names),
        })
    }

    /// Adds the names in the expression `text`. False when it calls a
    /// function of the netlist.
    fn text(&self, text: &str, names: &mut BTreeSet<String>) -> bool {
        let is_name = |c: char| c.is_ascii_alphanumeric() || c == '_' || c == '$';
        let mut rest = text;
        while let Some(start) = rest.find(|c: char| c.is_ascii_alphanumeric() || c == '_') {
            rest = &rest[start..];
            let end = rest.find(|c| !is_name(c)).unwrap_or(rest.len());
            let (word, after) = rest.split_at(end);
            rest = after;
            // (a number, with its unit: `1u`, `2.5meg`)
            if word.starts_with(|c: char| c.is_ascii_digit()) {
                continue;
            }
            let name = word.to_ascii_lowercase();
            if self.functions.contains(&name) {
                return false;
            }
            names.insert(name);
        }
        true
    }
}

/// The values on the line `line` that an expression can give.
fn values_of<'l, 's>(line: &'l Instance<'s>) -> Vec<&'l Value<'s>> {
    fn keyed<'l, 's>(params: &'l [KeyValue<'s>]) -> impl Iterator<Item = &'l Value<'s>> {
        params.iter().map(|kv| &kv.v)
    }
    match &line.ctx {
        InstanceCtx::Resistor(r) | InstanceCtx::Capacitor(r) | InstanceCtx::Inductor(r) => r
            .value
            .iter()
            .chain(r.positional.iter().map(|(_, v)| v))
            .chain(keyed(&r.params))
            .collect(),
        InstanceCtx::MOSFET(m) => m
            .positional
            .iter()
            .map(|(_, v)| v)
            .chain(keyed(&m.params))
            .collect(),
        InstanceCtx::BJT(q) => q
            .positional
            .iter()
            .map(|(_, v)| v)
            .chain(keyed(&q.params))
            .collect(),
        InstanceCtx::Diode(d) => d
            .positional
            .iter()
            .map(|(_, v)| v)
            .chain(keyed(&d.params))
            .collect(),
        InstanceCtx::Voltage(v) => v.source.dc.iter().map(|(_, v)| v).collect(),
        InstanceCtx::Current(i) => i.source.dc.iter().map(|(_, v)| v).collect(),
        InstanceCtx::Subckt(x) => keyed(&x.params).collect(),
        // (the design keeps nothing of the other lines)
        _ => Vec::new(),
    }
}
