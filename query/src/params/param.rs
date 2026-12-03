//! [`Netlist::resolve_param`]: the value of a parameter as seen from an
//! instance path, with its chain.

use super::{
    budget::on_big_stack,
    fail::Fail,
    fmt::cap_caveats,
    graph::Frame,
    path_m::path_m_caveats,
    resolver::Resolver,
    scope::{LastLine, Scope, scopes},
};
use crate::{
    Netlist,
    api::{QueryError, Resolved},
    names::suggest,
    paths::{InstanceScope, ScopeUse, instance_scope},
};

impl Netlist {
    /// The value of parameter `name` (any letter case) as seen in the scope
    /// of the instance `scope_path` (`""`: the top level), under
    /// `.option parhier`, with its chain. `temper` is the circuit
    /// temperature. A name with no definition on the path is `NotFound`,
    /// with close names; a value that cannot be computed is `unresolved`
    /// with the reason.
    pub fn resolve_param(&self, scope_path: &str, name: &str) -> Result<Resolved, QueryError> {
        on_big_stack(|| self.resolve_param_here(scope_path, name))?
    }

    fn resolve_param_here(&self, scope_path: &str, name: &str) -> Result<Resolved, QueryError> {
        let wanted = name.trim();
        if wanted.is_empty() {
            return Err(QueryError::BadArgument(
                "the parameter name is empty".to_owned(),
            ));
        }
        let (scopes, mut path_caveats) = self.param_scopes(scope_path)?;
        let mut r = Resolver::new(self, scopes);
        let k = r.last_level();
        path_caveats.extend(path_m_caveats(&mut r, k));
        let (shown, v) = if wanted.eq_ignore_ascii_case("temper") {
            ("temper".to_owned(), r.temperature())
        } else {
            let sym = self
                .syms
                .get(wanted)
                .filter(|&s| r.find(k, s).is_some())
                .ok_or_else(|| QueryError::NotFound {
                    what: "parameter".to_owned(),
                    name: wanted.to_owned(),
                    suggestions: visible_names(&r, k, wanted),
                })?;
            (self.syms.name(sym).to_owned(), r.resolve(k, sym))
        };
        let frame = Frame {
            deps: v.node.into_iter().collect(),
            ..Frame::with_caveats(path_caveats)
        };
        let mut res = r.answer(shown, v.value.map_err(Fail::into_reason), None, &frame);
        cap_caveats(&mut res.caveats);
        Ok(res)
    }

    /// The scopes of the instance path `scope_path` (`""`: the top level,
    /// also in a bare netlist), and the caveats of the path.
    fn param_scopes(&self, scope_path: &str) -> Result<(Vec<Scope>, Vec<String>), QueryError> {
        // a level that a DSPF flattens is an error for the parameters
        let InstanceScope {
            walk, mut caveats, ..
        } = instance_scope(self, scope_path, ScopeUse::Params)?;
        let Some(w) = walk else {
            return Ok((vec![Scope::top()], caveats));
        };
        caveats.extend(self.alter_caveats(&w));
        Ok((scopes(self, &w, LastLine::Instance), caveats))
    }
}

/// The parameter names defined on the path up to level `k` that are
/// close to `wanted`.
fn visible_names(r: &Resolver<'_>, k: usize, wanted: &str) -> Vec<String> {
    let net = r.net();
    let mut names: Vec<&str> = vec!["temper"];
    for s in (0..=k).map(|j| r.scope(j)) {
        if let Some((holder, i)) = s.x {
            let d = &net.defs[holder.idx()];
            names.extend(
                d.element_params(&d.elements[i])
                    .iter()
                    .filter(|p| Some(p.name) != r.m())
                    .map(|p| net.syms.name(p.name)),
            );
        }
        let d = &net.defs[s.def.idx()];
        names.extend(
            d.params
                .iter()
                .filter(|p| p.alter.is_none())
                .map(|p| net.syms.name(p.name)),
        );
        names.extend(d.defaults.iter().map(|p| net.syms.name(p.name)));
    }
    suggest(wanted, names.into_iter().map(|n| (n, n.to_owned())))
}
