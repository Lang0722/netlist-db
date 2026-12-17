//! A language server for HSPICE netlists, on the C++ engine that
//! `netlist-query` binds: the outline of a document, its folds, its
//! diagnostics, and from a name to its definition and to the places that
//! use it.
//!
//! The modules, from the wire to the answers:
//! - [`rpc`], [`uri`], [`lines`]: the messages of the protocol, the names
//!   of documents, and the columns of a line as the editor counts them;
//! - [`deck`]: a document with the files it includes, where the texts
//!   open in the editor stand for their files;
//! - [`parse`]: what a parse leaves (the deck, the outline, the
//!   diagnostics), without the parse tree;
//! - [`hover`], [`diagnostics`]: the texts of those answers; the engine
//!   gives the outline, the folds and the places of the files as written
//!   (`netlist_query::editor`), and what the names of a deck name, the
//!   calls and the nets (`netlist_query::language`);
//! - [`evaluate`], [`inlay`]: the values of parameters and elements, which
//!   `netlist-query` computes, in the scopes of a place of the text;
//! - [`evals`]: the evaluations of the session, each computed on a thread
//!   of its own;
//! - [`proto`]: those values as the protocol writes them;
//! - [`server`]: the state of a session and the dispatch of its messages.
//!
//! Beside the server, [`split`]: the command `netlist-lsp split`, which
//! writes the copy of a long file in parts that an editor takes, as the
//! engine plans it.
pub mod deck;
pub mod diagnostics;
pub mod evals;
pub mod evaluate;
pub mod hover;
pub mod inlay;
pub mod lines;
pub mod parse;
pub mod proto;
pub mod rpc;
pub mod server;
pub mod split;
pub mod uri;
