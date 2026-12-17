//! The evaluations of the decks of a session: the hierarchy facts of a
//! deck, or the session of its parse with a subckt as its root. The engine
//! keeps each one with its deck; here each is started once, on a thread
//! of its own. The session never waits for one: it asks again when it is
//! done.
use netlist_query::editor::Document;
use std::{
    collections::HashSet,
    panic::{AssertUnwindSafe, catch_unwind},
    path::{Path, PathBuf},
    sync::Arc,
    thread,
};

/// One evaluation of the deck of the open document `root`: its facts, or
/// the session with the subckt `top_cell` as its top cell
#[derive(Debug, Clone, PartialEq, Eq, Hash)]
pub struct EvalKey {
    pub root: PathBuf,
    pub top_cell: Option<String>,
}

/// An evaluation that ended
pub struct Loaded {
    pub key: EvalKey,
}

/// The evaluations that were started, each with the revision of its deck
#[derive(Default)]
pub struct Evaluations {
    started: HashSet<(EvalKey, u64)>,
}

impl Evaluations {
    /// Starts the evaluation `key` of `document`, the deck of `revision`,
    /// unless it was started. `deliver` is called on the thread of the
    /// evaluation when it ends. (One that fails leaves the deck without
    /// it: a request then answers without it when its time is over.)
    pub fn start(
        &mut self,
        key: EvalKey,
        revision: u64,
        document: Arc<Document>,
        deliver: impl FnOnce(Loaded) + Send + 'static,
    ) {
        if !self.started.insert((key.clone(), revision)) {
            return;
        }
        thread::spawn(move || {
            let _ = catch_unwind(AssertUnwindSafe(|| match &key.top_cell {
                Some(top) => document.evaluate_as_top(top),
                None => document.evaluate(),
            }));
            deliver(Loaded { key });
        });
    }

    /// Forgets the evaluations of the deck `root`, which is replaced or
    /// closed.
    pub fn forget(&mut self, root: &Path) {
        self.started.retain(|(key, _)| key.root != root);
    }
}
