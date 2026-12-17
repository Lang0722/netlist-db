//! A language server for HSPICE netlists, on the C++ engine that
//! `netlist-query` binds. The engine gives the answers (the outline, the
//! folds, the diagnostics, what the names of a deck name, the calls and
//! the nets, the hovers and the hints, with their values): this crate is
//! the protocol around them.
//!
//! The modules, from the wire to the answers:
//! - [`rpc`], [`uri`], [`lines`]: the messages of the protocol, the names
//!   of documents, and the columns of a line as the editor counts them;
//! - [`deck`]: a document with the files it includes, where the texts
//!   open in the editor stand for their files, and the places in them;
//!   what a parse leaves (the deck and its faults);
//! - [`evals`]: the evaluations of the decks, each computed on a thread of
//!   its own;
//! - [`proto`]: the answers as the protocol writes them;
//! - [`server`]: the state of a session and the dispatch of its messages.
//!
//! Beside the server, [`split`]: the command `netlist-lsp split`, which
//! writes the copy of a long file in parts that an editor takes, as the
//! engine plans it.
pub mod deck;
pub mod evals;
pub mod lines;
pub mod proto;
pub mod rpc;
pub mod server;
pub mod split;
pub mod uri;
