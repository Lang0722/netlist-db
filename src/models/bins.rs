//! A bin as its model card defines it: which limits it sets, and their
//! values at a level (the rules on the numbers are in `bin_rules`).

use super::{
    bin_rules::{Across, Limits},
    error::SelectError,
};
use crate::{
    ast::{KeyValue, Model, Value},
    eval::Scope,
};

/// The parameters of a bin that its ranges are made of
pub(super) const LIMITS: [&str; 8] = [
    "lmin",
    "lmax",
    "wmin",
    "wmax",
    "nfinmin",
    "nfinmax",
    "wsheetmin",
    "wsheetmax",
];

/// The first parameter `key` of the model card `model`
fn param<'m, 's>(model: &'m Model<'s>, key: &str) -> Option<&'m KeyValue<'s>> {
    model
        .params
        .iter()
        .find(|kv| kv.k.eq_ignore_ascii_case(key))
}

/// What the bin `model` limits, or `None` if it does not set the limits of its
/// level (see [`Across::of`])
pub(super) fn bin_across(model: &Model<'_>) -> Option<Across> {
    let finfet = param(model, "level").is_some_and(|kv| matches!(kv.v, Value::Num(72.0)));
    Across::of(|key| param(model, key).is_some(), finfet)
}

/// The ranges of the bin `model`, evaluated in `scope`. Of a limit given twice,
/// the first one counts (deck `mdl_dup_keys`).
pub(super) fn limits(
    model: &Model<'_>,
    scope: &Scope<'_>,
    scalm: f64,
) -> Result<Limits, SelectError> {
    let across =
        bin_across(model).ok_or_else(|| SelectError::MissingLimits(model.name.to_string()))?;
    let param = |key: &str, factor: f64| -> Result<f64, SelectError> {
        let Some(kv) = param(model, key) else {
            return Err(SelectError::MissingLimits(model.name.to_string()));
        };
        scope
            .eval(&kv.v)
            .map(|v| v * factor)
            .map_err(|error| SelectError::Eval {
                what: format!("{} of model `{}`", key.to_ascii_uppercase(), model.name),
                error,
            })
    };
    let range = |set: bool, min: &str, max: &str, factor: f64| {
        Ok::<_, SelectError>(if set {
            Some((param(min, factor)?, param(max, factor)?))
        } else {
            None
        })
    };
    Ok(Limits {
        lmin: param("lmin", scalm)?,
        lmax: param("lmax", scalm)?,
        width: range(across.width, "wmin", "wmax", scalm)?,
        fins: range(across.fins, "nfinmin", "nfinmax", 1.0)?,
        sheet: range(across.sheet, "wsheetmin", "wsheetmax", scalm)?,
    })
}
