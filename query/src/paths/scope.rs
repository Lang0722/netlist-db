//! The scope that an instance path names ([`instance_scope`]), for the
//! queries that read the parameters or the nets of an instance.

use super::{
    search::walk,
    walk::{Walk, Want},
};
use crate::{
    Netlist,
    api::QueryError,
    model::{ElemKind, Root},
};

/// What a caller of [`instance_scope`] reads in the scope; it words the
/// errors.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum ScopeUse {
    /// Parameters (`resolve_param`).
    Params,
    /// Nets (`net_info`, `trace_net`).
    Nets,
}

/// The scope that an instance path names (see [`instance_scope`]).
pub(crate) struct InstanceScope {
    /// The walked path; `None` for the top level of a bare netlist.
    pub(crate) walk: Option<Walk>,
    /// The caveats of the path: those of the walk, then
    /// [`Netlist::path_caveats`].
    pub(crate) caveats: Vec<String>,
}

/// The instance that `scope_path` names (`""`: the root; in a bare
/// netlist, the top level), as a scope for `used`. A device, or an `X` line
/// with no visible definition, is not a scope.
pub(crate) fn instance_scope(
    net: &Netlist,
    scope_path: &str,
    used: ScopeUse,
) -> Result<InstanceScope, QueryError> {
    let p = scope_path.trim();
    if (p.is_empty() || p == ".") && net.root == Root::None {
        return Ok(InstanceScope {
            walk: None,
            caveats: Vec::new(),
        });
    }
    let mut w = walk(net, p, Want::Instance)?;
    if let Some((holder, i)) = w.element() {
        let e = &net.defs[holder.idx()].elements[i];
        if e.kind != ElemKind::Instance {
            let instead = match used {
                ScopeUse::Params => "resolve_element for its parameters",
                ScopeUse::Nets => "element_info for its nets",
            };
            return Err(QueryError::BadArgument(format!(
                "`{}` is a {}, not a subckt instance: give the path of the instance that holds it (or use {instead})",
                w.path,
                e.kind.name()
            )));
        }
        if w.binding().is_none() {
            let lacks = match used {
                ScopeUse::Params => "scope",
                ScopeUse::Nets => "nets",
            };
            return Err(QueryError::BadArgument(format!(
                "`{}` calls subckt `{}`, which has no visible definition on this path (diagnostic `unresolved_subckt`): it has no {lacks}",
                w.path,
                e.callee.map_or("", |c| net.syms.name(c))
            )));
        }
    }
    let mut caveats = std::mem::take(&mut w.caveats);
    caveats.extend(net.path_caveats(&w));
    Ok(InstanceScope {
        walk: Some(w),
        caveats,
    })
}
