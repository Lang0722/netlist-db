//! The diagnostics that the session publishes. A document has those that
//! each open deck found in it: the parse of the deck (what the parser could
//! not read) and its evaluation (what the loader of `netlist-query` found:
//! an `X` line with no subckt, a parameter that nothing defines). The
//! protocol replaces all the diagnostics of a document at once, so this
//! keeps what each deck found, and publishes a document when its list
//! changed.
use crate::rpc::notification;
use serde_json::{Value, json};
use std::{
    collections::{BTreeSet, HashMap},
    path::{Path, PathBuf},
};

/// Where a deck found diagnostics
#[derive(Debug, Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Source {
    Parse,
    Evaluation,
}

/// The diagnostics of documents, by URI, in the form of the protocol
pub type ByDocument = HashMap<String, Vec<Value>>;

#[derive(Default)]
pub struct Problems {
    /// What each source of the deck of a document found, by URI
    found: HashMap<(PathBuf, Source), ByDocument>,
    /// The list that the editor has for each URI
    published: HashMap<String, Vec<Value>>,
}

/// The notification that publishes the diagnostics of the document `uri`
fn publish(uri: &str, diagnostics: &[Value]) -> Value {
    notification(
        "textDocument/publishDiagnostics",
        json!({"uri": uri, "diagnostics": diagnostics}),
    )
}

impl Problems {
    /// Whether `source` of the deck of `root` found something
    pub fn has(&self, root: &Path, source: Source) -> bool {
        self.found
            .get(&(root.to_path_buf(), source))
            .is_some_and(|found| found.values().any(|list| !list.is_empty()))
    }

    /// All that the decks found in the document `uri`: by deck and
    /// source, and each diagnostic once (two decks that read one file
    /// find the same in it).
    fn of(&self, uri: &str) -> Vec<Value> {
        let mut sources: Vec<&(PathBuf, Source)> = self
            .found
            .iter()
            .filter(|(_, found)| found.contains_key(uri))
            .map(|(source, _)| source)
            .collect();
        sources.sort();
        let mut all: Vec<Value> = Vec::new();
        for source in sources {
            for diagnostic in &self.found[source][uri] {
                if !all.contains(diagnostic) {
                    all.push(diagnostic.clone());
                }
            }
        }
        all
    }

    /// Publishes the document `uri` on `out` when its list changed; a
    /// document that was not published yet, only with a list that is not
    /// empty, or when `first` is set (the document of a deck is published
    /// once it is parsed, also with nothing to say).
    fn refresh(&mut self, uri: &str, first: bool, out: &mut Vec<Value>) {
        let now = self.of(uri);
        let changed = match self.published.get(uri) {
            Some(before) => *before != now,
            None => first || !now.is_empty(),
        };
        if changed {
            out.push(publish(uri, &now));
            self.published.insert(uri.to_owned(), now);
        }
    }

    /// The sources `found` of the deck of the document `root`, whose URI
    /// is `uri`, found these lists: publishes on `out` the documents
    /// whose list this changes, each once (the parse and the evaluation
    /// of one text are given together, so that no list is published
    /// with the parse of the new text and the evaluation of the old).
    pub fn set(
        &mut self,
        root: &Path,
        uri: &str,
        found: Vec<(Source, ByDocument)>,
        out: &mut Vec<Value>,
    ) {
        let mut touched = BTreeSet::new();
        for (source, found) in found {
            touched.extend(found.keys().cloned());
            let before = self.found.insert((root.to_path_buf(), source), found);
            touched.extend(before.into_iter().flat_map(ByDocument::into_keys));
        }
        // (its own document first)
        self.refresh(uri, true, out);
        for other in touched.iter().filter(|other| *other != uri) {
            self.refresh(other, false, out);
        }
    }

    /// The document `root`, whose URI is `uri`, was closed: what its deck
    /// found is taken back, and the document is published with what the
    /// other decks found in it (most often nothing).
    pub fn close(&mut self, root: &Path, uri: &str, out: &mut Vec<Value>) {
        let mut touched = BTreeSet::new();
        for source in [Source::Parse, Source::Evaluation] {
            if let Some(found) = self.found.remove(&(root.to_path_buf(), source)) {
                touched.extend(found.into_keys());
            }
        }
        let now = self.of(uri);
        out.push(publish(uri, &now));
        if now.is_empty() {
            self.published.remove(uri);
        } else {
            self.published.insert(uri.to_owned(), now);
        }
        for other in touched.iter().filter(|other| *other != uri) {
            self.refresh(other, false, out);
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn found(uri: &str, messages: &[&str]) -> ByDocument {
        let list = messages.iter().map(|m| json!({"message": m})).collect();
        HashMap::from([(uri.to_owned(), list)])
    }

    /// The lists that `out` publishes, as `uri: messages`
    fn published(out: &[Value]) -> Vec<String> {
        out.iter()
            .map(|message| {
                let params = &message["params"];
                let messages: Vec<&str> = params["diagnostics"]
                    .as_array()
                    .unwrap()
                    .iter()
                    .map(|d| d["message"].as_str().unwrap())
                    .collect();
                format!(
                    "{}: {}",
                    params["uri"].as_str().unwrap(),
                    messages.join(",")
                )
            })
            .collect()
    }

    #[test]
    fn a_document_is_published_when_its_list_changes() {
        let (top, cells) = (Path::new("/top.sp"), Path::new("/cells.inc"));
        let parse = |messages: &[&str]| vec![(Source::Parse, found("cells", messages))];
        let evaluation = |messages: &[&str]| vec![(Source::Evaluation, found("cells", messages))];
        let mut problems = Problems::default();
        let mut out = Vec::new();
        // the first parse publishes its document, also with nothing
        let nothing = || vec![(Source::Parse, ByDocument::new())];
        problems.set(top, "top", nothing(), &mut out);
        // the same again: nothing
        problems.set(top, "top", nothing(), &mut out);
        assert_eq!(published(&out), ["top: "]);

        // two decks find the same in a file: it is there once
        out.clear();
        problems.set(top, "top", evaluation(&["e"]), &mut out);
        let both = [parse(&["p"]), evaluation(&["e"])].concat();
        problems.set(cells, "cells", both, &mut out);
        assert_eq!(published(&out), ["cells: e", "cells: p,e"]);
        assert!(problems.has(top, Source::Evaluation));
        assert!(!problems.has(top, Source::Parse));

        // a closed document keeps what the other deck found in it
        out.clear();
        problems.close(cells, "cells", &mut out);
        assert_eq!(published(&out), ["cells: e"]);
        out.clear();
        problems.set(top, "top", evaluation(&[]), &mut out);
        assert_eq!(published(&out), ["cells: "]);
    }
}
