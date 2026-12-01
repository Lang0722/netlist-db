//! The subckts that an instance path can re-enter: those on a cycle of calls,
//! and those whose lines lead to one.

use crate::{AST, Subckt, instance::InstanceCtx};
use rustc_hash::{FxHashMap as HashMap, FxHashSet as HashSet};

impl<'s> AST<'s> {
    /// The subckts on a cycle of calls, and those whose lines lead to such a
    /// cycle. A call goes by name, so this holds each subckt that an instance
    /// path can re-enter. Only under these subckts do the counts depend on the
    /// path above.
    pub(crate) fn reentrant_defs(&self) -> Vec<&Subckt<'s>> {
        let mut defs = Vec::new();
        let mut calls = HashMap::default();
        collect_calls(self, None, &mut defs, &mut calls);
        let reaching = names_that_reach_a_cycle(&calls);
        defs.retain(|def| reaching.contains(def.name.to_lowercase().as_str()));
        defs
    }
}

/// Adds to `defs` the subckts of `ast` and of its branches, and to `calls` the
/// lowercase names that the lines of each subckt call. `owner`: the name of the
/// subckt that `ast` is in.
fn collect_calls<'a, 's>(
    ast: &'a AST<'s>,
    owner: Option<&'a str>,
    defs: &mut Vec<&'a Subckt<'s>>,
    calls: &mut HashMap<&'a str, HashSet<String>>,
) {
    if let Some(owner) = owner {
        for inst in &ast.instance {
            if let InstanceCtx::Subckt(x) = &inst.ctx {
                calls
                    .entry(owner)
                    .or_default()
                    .insert(x.cktname.to_lowercase());
            }
        }
    }
    for branch in ast.cond.iter().flat_map(|block| &block.branches) {
        collect_calls(&branch.ast, owner, defs, calls);
    }
    for (name, def) in &ast.subckt {
        defs.push(def);
        collect_calls(&def.ast, Some(name), defs, calls);
    }
}

/// The names in `calls` that are on a cycle or lead to one. The search keeps an
/// explicit stack, because a chain of calls can be long.
fn names_that_reach_a_cycle<'c>(calls: &'c HashMap<&str, HashSet<String>>) -> HashSet<&'c str> {
    let mut open = HashSet::default();
    let mut done = HashSet::default();
    let mut reaching = HashSet::default();
    for (&start, callees) in calls {
        if done.contains(start) {
            continue;
        }
        open.insert(start);
        let mut stack = vec![(start, callees.iter())];
        while let Some((name, next)) = stack.last_mut() {
            let name = *name;
            let Some(callee) = next.next() else {
                stack.pop();
                open.remove(name);
                done.insert(name);
                if reaching.contains(name)
                    && let Some((caller, _)) = stack.last()
                {
                    reaching.insert(*caller);
                }
                continue;
            };
            let callee = callee.as_str();
            if open.contains(callee) || reaching.contains(callee) {
                reaching.insert(name);
            } else if !done.contains(callee)
                && let Some((&key, more)) = calls.get_key_value(callee)
            {
                open.insert(key);
                stack.push((key, more.iter()));
            }
        }
    }
    reaching
}
