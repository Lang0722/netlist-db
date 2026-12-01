//! The MOSFET models of one level, by name: the models of an exact name, and
//! the bins `name.N` of each name in netlist order.

use super::{bin_rules::Limits, bins::bin_across, error::SelectError};
use crate::ast::{Model, ModelType};
use rustc_hash::FxHashMap as HashMap;
use std::cell::OnceCell;

/// The models of one level (the top level, or a subckt), by lowercase name
pub(super) struct ModelIndex<'a, 's> {
    /// the model of each name without a dot (the last one, if one is defined
    /// twice)
    pub(super) exact: HashMap<String, &'a Model<'s>>,
    /// the bins `name.suffix` of each `name`, in netlist order
    pub(super) bins: HashMap<String, Vec<Bin<'a, 's>>>,
}

pub(super) struct Bin<'a, 's> {
    pub(super) model: &'a Model<'s>,
    /// whether it sets the limits of its level
    pub(super) complete: bool,
    /// its ranges if they read no parameter (they are the same everywhere),
    /// once computed: `None` if they read one
    pub(super) fixed: OnceCell<Option<Result<Limits, SelectError>>>,
}

impl<'a, 's> ModelIndex<'a, 's> {
    pub(super) fn new(models: impl IntoIterator<Item = &'a Model<'s>>) -> Self {
        let mut index = Self {
            exact: HashMap::default(),
            bins: HashMap::default(),
        };
        for model in models {
            // (no other type serves an M line, and it hides nothing: decks
            // `mt_*`, `mdl_diode_on_m`)
            if !matches!(model.model_type, ModelType::NMOS | ModelType::PMOS) {
                continue;
            }
            let name = model.name.to_ascii_lowercase();
            match name.split_once('.') {
                None => {
                    index.exact.insert(name, model);
                }
                // a bin of `base`, any suffix; `a.b.1` is of no use
                Some((base, suffix))
                    if !base.is_empty() && !suffix.is_empty() && !suffix.contains('.') =>
                {
                    index.bins.entry(base.to_owned()).or_default().push(Bin {
                        model,
                        complete: bin_across(model).is_some(),
                        fixed: OnceCell::new(),
                    });
                }
                Some(_) => {}
            }
        }
        index
    }

    /// Whether a model or bins of the lowercase name `key` are here
    pub(super) fn names(&self, key: &str) -> bool {
        self.exact.contains_key(key) || self.bins.contains_key(key)
    }
}
