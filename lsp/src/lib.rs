//! A language server for HSPICE netlists, on the parser of `netlist-db`:
//! the outline of a document, its folds, its diagnostics, and from a name
//! to its definition and to the places that use it.
//!
//! The modules, from the wire to the answers:
//! - [`rpc`], [`uri`], [`lines`], [`joins`]: the messages of the protocol,
//!   the names of documents, the places in a text as the editor counts
//!   them, and the places of the lines that a `\` joins;
//! - [`deck`]: the parse of a document with the files it includes, where
//!   the texts open in the editor stand for their files;
//! - [`index`]: the names that each level of a deck defines, and the
//!   places that name a definition;
//! - [`resolve`], [`hover`], [`symbols`], [`fold`], [`diagnostics`]: the
//!   answers, as plain values;
//! - [`evaluate`], [`inlay`]: the values of parameters and elements, which
//!   `netlist-query` computes, in the scopes of a place of the text;
//! - [`evals`]: the evaluations of the session, each loaded on a thread
//!   of its own;
//! - [`proto`]: those values as the protocol writes them;
//! - [`problems`]: the diagnostics of each document that the session
//!   published, from the parse and the evaluation of each deck;
//! - [`server`]: the state of a session and the dispatch of its messages.
pub mod deck;
pub mod diagnostics;
pub mod evals;
pub mod evaluate;
pub mod fold;
pub mod hover;
pub mod index;
pub mod inlay;
pub mod joins;
pub mod lines;
pub mod problems;
pub mod proto;
pub mod resolve;
pub mod rpc;
pub mod server;
pub mod symbols;
pub mod uri;
