//! The statements of a netlist other than element lines (values, models,
//! `.param` functions, `.data`, unknown commands), as builder types (texts
//! are [`Span`]s) and, through the `Builder` derive, as built types (texts
//! are `&str`).
//!
//! The parse structure (the segments of a file, `.subckt` bodies, title
//! and `.end` lines) is in [`crate::parse_tree`]; its types are also here,
//! at their earlier paths.

use crate::span::Span;
use netlist_macros::Builder;

pub use crate::parse_tree::{
    ASTBuilder, AfterEnd, CondLine, LocalAST, Segment, SubcktBuilder, TitleLineInfo,
};

#[derive(Debug, Clone, Copy, Builder)]
pub enum ValueBuilder {
    Num(f64),
    Expr(Span),
}

#[derive(Debug, Clone, Default, Copy, Builder)]
pub struct KeyValueBuilder {
    pub k: Span,
    pub v: ValueBuilder,
}

#[derive(Debug, Clone, Copy, Builder)]
pub enum TokenBuilder {
    KV(KeyValueBuilder),
    Value(ValueBuilder),
    V(Span),
    I(Span),
}

/// A `.param` function definition: `.param f(a,b)='a*b'`.
#[derive(Debug, Clone, Builder)]
pub struct ParamFuncBuilder {
    pub name: Span,
    pub args: Vec<Span>,
    /// The expression, without its quotes.
    pub body: Span,
}

/// A dot-command that is not modeled (e.g. `.tran`, `.meas`, `.global`).
#[derive(Debug, Clone, Builder)]
pub struct UnknownBuilder {
    pub cmd: Span,
    /// best-effort tokens; see `raw` for the exact text
    pub tokens: Vec<TokenBuilder>,
    /// the statement text after the command name, verbatim
    /// (including continuation lines)
    pub raw: Span,
}

#[derive(Debug, Clone, Builder)]
pub struct ModelBuilder {
    pub name: Span,
    pub model_type: ModelTypeBuilder,
    pub params: Vec<KeyValueBuilder>,
}

#[derive(Debug, Clone, Copy, Builder)]
pub enum ModelTypeBuilder {
    /// operational amplifier model
    AMP,
    /// capacitor model
    C,
    /// magnetic core model
    CORE,
    /// diode model
    D,
    /// inductor model or magnetic core mutual inductor model
    L,
    /// n-channel JFET model
    NJF,
    /// n-channel MOSFET model
    NMOS,
    /// npn BJT model
    NPN,
    /// optimization model
    OPT,
    /// p-channel JFET model
    PJF,
    /// p-channel MOSFET model
    PMOS,
    /// pnp BJT model
    PNP,
    /// resistor model
    R,
    /// lossy transmission line model (lumped)
    U,
    /// lossy transmission line model
    W,
    /// S-parameter
    S,
    Unknown(Span),
}

#[derive(Debug, Clone, Builder)]
pub struct DataBuilder {
    pub name: Span,
    pub values: DataValuesBuilder,
}
#[derive(Debug, Clone, Builder)]
pub enum DataValuesBuilder {
    InlineExpr {
        params: Vec<Span>,
        values: Vec<ValueBuilder>,
    },
    InlineNum {
        params: Vec<Span>,
        values: Vec<f64>,
    },
    /// Concatenated (series merging) data files to use.
    MER(DataFilesBuilder),
    /// Column-laminated (parallel merging) data files to use.
    LAM(DataFilesBuilder),
}
#[derive(Debug, Clone, Builder)]
pub struct DataFilesBuilder {
    pub files: Vec<DataFileBuilder>,
    pub out: Option<Span>,
}
#[derive(Debug, Clone, Builder)]
pub struct DataFileBuilder {
    pub file: Span,
    pub pname_col_num: Vec<PnameColNumBuilder>,
}

#[derive(Debug, Clone, Builder)]
pub struct PnameColNumBuilder {
    pub pname: Span,
    pub col_num: usize,
}

impl Default for ValueBuilder {
    #[inline]
    fn default() -> Self {
        Self::Num(0.0)
    }
}

impl From<(&str, Span)> for ModelTypeBuilder {
    #[inline]
    fn from(value: (&str, Span)) -> Self {
        let (_str, _type) = value;
        match _str.to_uppercase().as_str() {
            "AMP" => Self::AMP,
            "C" => Self::C,
            "CORE" => Self::CORE,
            "D" => Self::D,
            "L" => Self::L,
            "NJF" => Self::NJF,
            "NMOS" => Self::NMOS,
            "NPN" => Self::NPN,
            "OPT" => Self::OPT,
            "PJF" => Self::PJF,
            "PMOS" => Self::PMOS,
            "PNP" => Self::PNP,
            "R" => Self::R,
            "U" => Self::U,
            "W" => Self::W,
            "S" => Self::S,
            _ => Self::Unknown(_type),
        }
    }
}
