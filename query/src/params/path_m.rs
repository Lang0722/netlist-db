//! The caveats of the `X` lines on a path whose `m` is an expression with
//! a value of zero or less, for the three queries of parameter
//! resolution.

use super::{
    reasons,
    resolver::{Resolver, Statistical},
    scope::Text,
};

/// The caveats of the `X` lines that make levels `1..=upto` and whose
/// `m` is an expression with a value of zero or less: HSPICE rejects
/// the deck (golden `m_expr_zero`). `m` is evaluated in the scope of
/// the line, not in the new instance (golden `ovr_scope_more_local`).
/// A number as written is checked by `path_caveats`.
pub(super) fn path_m_caveats(r: &mut Resolver<'_>, upto: usize) -> Vec<String> {
    let net = r.net();
    let mut out = Vec::new();
    let Some(m) = r.m() else { return out };
    for j in 1..=upto {
        let Some((holder, i)) = r.scope(j).x else {
            continue;
        };
        let d = &net.defs[holder.idx()];
        let e = &d.elements[i];
        let Some(p) = d.element_params(e).iter().rfind(|p| p.name == m) else {
            continue;
        };
        if p.num.is_some() || net.m_not_positive(d, e, m).is_some() {
            continue;
        }
        if let (Ok(v), _) = r.eval_param(p, j - 1, Statistical::Rejected, Text::Body)
            && v <= 0.0
        {
            out.push(reasons::m_not_positive(
                &r.scope(j).path,
                &net.param_shown(p),
                v,
            ));
        }
    }
    out
}
