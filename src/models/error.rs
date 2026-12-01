//! Why no model could be chosen for a MOSFET, or why a line that holds
//! MOSFETs could not be followed.

use super::short::Short;
use crate::{eval::EvalError, hierarchy::MAX_HIERARCHY_DEPTH};
use core::fmt;

/// Why no model could be chosen
#[derive(Debug, Clone, PartialEq)]
pub enum SelectError {
    /// No model of this name, and no bins `name.N`
    NoModel(String),
    /// Bins `name.N` exist, but no bin holds this length and width
    NoBin {
        name: String,
        l: f64,
        w: f64,
        bins: usize,
    },
    /// A bin of the name does not set its four limits
    MissingLimits(String),
    /// A value (L, W, or a limit of a bin) could not be computed
    Eval { what: String, error: EvalError },
    /// An `X` line calls this name, and no subckt of this name is on the
    /// line's instance path. HSPICE stops there. This is the one error that
    /// does not concern a MOSFET: the MOSFETs below the line are not known.
    NoSubckt(String),
    /// More than 7 nodes before the model name of a MOSFET. HSPICE stops there
    /// (deck `q_nodes_8`).
    TooManyNodes { name: String, nodes: usize },
    /// A word that starts with a digit after the fourth node of a MOSFET, and
    /// the model name after it. HSPICE stops there: "Model name is missing"
    /// (deck `q_digit_word_5`). A sixth or seventh node can start with a digit.
    DigitFifthWord { name: String, word: String },
    /// The condition of an `.if` or `.elseif` line could not be computed.
    /// HSPICE stops there. This error does not concern a MOSFET: the block
    /// counts no line.
    Condition { cond: String, error: EvalError },
    /// A size of a MOSFET that is not positive (L, M), or negative (W, NF).
    /// HSPICE stops there (decks `m_l_neg`, `m_l_zero`, `m_w_neg`, `m_nf_neg`,
    /// `m_m_zero`).
    BadSize { what: &'static str, value: f64 },
    /// An `X` line whose node count is not that of the subckt. HSPICE stops
    /// there. The MOSFETs below the line are not counted.
    NodeCount {
        subckt: String,
        ports: usize,
        nodes: usize,
    },
    /// An `X` line inside the definition that it calls. HSPICE stops there. The
    /// MOSFETs below the line are not counted.
    Recursive(String),
    /// An `X` line below [`MAX_HIERARCHY_DEPTH`] levels. HSPICE reads deeper
    /// hierarchies. The MOSFETs below the line are not counted.
    TooDeep(String),
}

impl SelectError {
    /// Whether this row stands for a MOSFET: the other ones stand for a line
    /// that holds an unknown number of them, or none
    pub fn is_mosfet(&self) -> bool {
        !matches!(
            self,
            Self::NoSubckt(_)
                | Self::Condition { .. }
                | Self::NodeCount { .. }
                | Self::Recursive(_)
                | Self::TooDeep(_)
        )
    }
}

impl fmt::Display for SelectError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            Self::NoModel(name) => write!(f, "no model `{name}`, nor bins `{name}.N`"),
            Self::NoBin { name, l, w, bins } => write!(
                f,
                "none of the {bins} bins `{name}.N` holds L={}, W={}",
                Short(*l),
                Short(*w)
            ),
            Self::MissingLimits(model) => write!(
                f,
                "model `{model}` has a `.` in its name: it must set LMIN, LMAX, WMIN and WMAX \
                 (at level 72: LMIN, LMAX, and NFINMIN and NFINMAX, or WSHEETMIN and WSHEETMAX)"
            ),
            Self::Eval { what, error } => write!(f, "{what}: {error}"),
            Self::NoSubckt(name) => write!(
                f,
                "X line with no definition of subckt `{name}`: the MOSFETs below it are not counted"
            ),
            Self::TooManyNodes { name, nodes } => write!(
                f,
                "{nodes} nodes before the model name `{name}`: HSPICE reads at most 7"
            ),
            Self::DigitFifthWord { name, word } => write!(
                f,
                "the word `{word}` after the fourth node, before the model name `{name}`: \
                 HSPICE wants the model name there, and a model name starts with a letter"
            ),
            Self::Condition { cond, error } => write!(
                f,
                "the `.if` condition `{cond}` cannot be computed ({error}): the block is not counted"
            ),
            Self::BadSize { what, value } => {
                write!(f, "{what}={}: HSPICE stops at this size", Short(*value))
            }
            Self::NodeCount {
                subckt,
                ports,
                nodes,
            } => write!(
                f,
                "X line with {nodes} nodes, and subckt `{subckt}` has {ports}: \
                 the MOSFETs below it are not counted"
            ),
            Self::Recursive(name) => write!(
                f,
                "X line inside the definition of subckt `{name}`, which it calls: \
                 the MOSFETs below it are not counted"
            ),
            Self::TooDeep(name) => write!(
                f,
                "X line of subckt `{name}` below {MAX_HIERARCHY_DEPTH} levels: \
                 the MOSFETs below it are not counted"
            ),
        }
    }
}

impl std::error::Error for SelectError {}
