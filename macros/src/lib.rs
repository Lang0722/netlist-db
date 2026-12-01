//! The `Builder` derive of `netlist-db`: the built twin of each builder type.
use proc_macro::TokenStream;
use syn::{DeriveInput, parse_macro_input};
mod builder;

/// Writes the built twin of a builder type `XBuilder`: the type `X<'s>`
/// and its `Builder` impl (see `builder::inner`).
#[proc_macro_derive(Builder)]
pub fn macro_group(input: TokenStream) -> TokenStream {
    let ast = parse_macro_input!(input as DeriveInput);
    let toks = builder::inner(&ast).unwrap_or_else(|err| err.to_compile_error());
    toks.into()
}
