//! A language server for HSPICE netlists, on the parser of `netlist-db`:
//! the outline of a document, its folds, its diagnostics, and from a name
//! to its definition and to the places that use it.
//!
//! The modules, from the wire to the answers:
//! - [`rpc`], [`uri`], [`lines`]: the messages of the protocol, the names
//!   of documents, and the places in a text as the editor counts them;
//! - [`deck`]: the parse of a document with the files it includes, where
//!   the texts open in the editor stand for their files;
//! - [`index`]: the names that each level of a deck defines, and the
//!   places that name a definition;
//! - [`resolve`], [`hover`], [`symbols`], [`fold`], [`diagnostics`]: the
//!   answers, as plain values;
//! - [`proto`]: those values as the protocol writes them;
//! - [`server`]: the state of a session and the dispatch of its messages.
pub mod deck;
pub mod diagnostics;
pub mod fold;
pub mod hover;
pub mod index;
pub mod lines;
pub mod proto;
pub mod resolve;
pub mod rpc;
pub mod server;
pub mod symbols;
pub mod uri;
