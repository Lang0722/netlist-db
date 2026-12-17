//! The evaluations of a session: the hierarchy facts of a deck, or a
//! session of its parse rooted at a subckt. Each one is computed once, on
//! a thread of its own, and kept while the deck is the same. The session
//! never waits for one: it asks again when it is done.
use crate::evaluate::{EvalKey, Evaluated};
use netlist_query::{Netlist, editor::Document};
use std::{
    collections::HashMap,
    panic::{AssertUnwindSafe, catch_unwind},
    path::Path,
    sync::Arc,
    thread,
};

/// The most evaluations of one deck with a subckt as its top cell that
/// are kept; the oldest goes first.
const MAX_TOP_CELLS: usize = 4;

/// An evaluation that ended: `key` of the deck of `revision`
pub struct Loaded {
    pub key: EvalKey,
    pub revision: u64,
    pub result: Result<Box<Netlist>, String>,
}

enum State {
    Loading,
    Done(Result<Box<Netlist>, String>),
}

struct Entry {
    /// The revision of the deck
    revision: u64,
    /// When the entry was made, to find the oldest
    added: u64,
    state: State,
}

#[derive(Default)]
pub struct EvalCache {
    entries: HashMap<EvalKey, Entry>,
    clock: u64,
}

/// Computes the evaluation `key` of `document`.
fn evaluate(key: &EvalKey, document: &Arc<Document>) -> Result<Netlist, String> {
    match &key.top_cell {
        Some(top) => document.rooted(top),
        None => {
            document.evaluate();
            Document::session(document).ok_or_else(|| "the document cannot be read".to_owned())
        }
    }
}

impl EvalCache {
    /// The evaluation `key` of the deck of `revision`
    pub fn get(&self, key: &EvalKey, revision: u64) -> Evaluated<'_> {
        match self.entries.get(key) {
            Some(Entry {
                revision: loaded,
                state: State::Done(result),
                ..
            }) if *loaded == revision => match result {
                Ok(net) => Evaluated::Ready(net),
                Err(why) => Evaluated::Failed(why),
            },
            _ => Evaluated::Pending,
        }
    }

    /// Starts the evaluation `key` of `document`, the deck of `revision`,
    /// unless it is running or done. `deliver` gets the result, on the
    /// thread of the evaluation; the holder gives it to
    /// [`EvalCache::finish`].
    pub fn start(
        &mut self,
        key: EvalKey,
        revision: u64,
        document: Arc<Document>,
        deliver: impl FnOnce(Loaded) + Send + 'static,
    ) {
        if self
            .entries
            .get(&key)
            .is_some_and(|e| e.revision == revision)
        {
            return;
        }
        self.clock += 1;
        let entry = Entry {
            revision,
            added: self.clock,
            state: State::Loading,
        };
        self.entries.insert(key.clone(), entry);
        self.drop_old_top_cells(&key.root);
        thread::spawn(move || {
            let result = catch_unwind(AssertUnwindSafe(|| evaluate(&key, &document)))
                .unwrap_or_else(|_| Err("the evaluation of the deck failed".to_owned()))
                .map(Box::new);
            deliver(Loaded {
                key,
                revision,
                result,
            });
        });
    }

    /// Keeps the result of an evaluation, unless the deck changed since it
    /// started (a newer evaluation of the key is then the one to keep).
    pub fn finish(&mut self, loaded: Loaded) {
        if let Some(entry) = self.entries.get_mut(&loaded.key)
            && entry.revision == loaded.revision
        {
            entry.state = State::Done(loaded.result);
        }
    }

    /// Drops the evaluations of the deck `root`.
    pub fn forget(&mut self, root: &Path) {
        self.entries.retain(|key, _| key.root != root);
    }

    fn drop_old_top_cells(&mut self, root: &Path) {
        let of_root = |key: &EvalKey| key.root == root && key.top_cell.is_some();
        while self.entries.keys().filter(|key| of_root(key)).count() > MAX_TOP_CELLS {
            let oldest = self
                .entries
                .iter()
                .filter(|(key, _)| of_root(key))
                .min_by_key(|(_, entry)| entry.added)
                .map(|(key, _)| key.clone());
            match oldest {
                Some(key) => self.entries.remove(&key),
                None => break,
            };
        }
    }
}
