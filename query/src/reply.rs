//! From the JSON of the engine to the types of `api`.
//!
//! The engine writes an answer with the field names of the answer types,
//! so an answer is read by its `Deserialize`. An error is
//! `{"error": {"kind", "message", "suggestions"}}`, and a name that was
//! not found has `what` and `name` beside them.

use crate::{Diagnostic, Level, LoadError, Loc, QueryError, engine::Reply};
use serde::{Deserialize, Deserializer, de::DeserializeOwned};
use std::{collections::BTreeSet, sync::Mutex};

/// The answer of a query from its reply.
pub(crate) fn answer<T: DeserializeOwned>(reply: Reply) -> Result<T, QueryError> {
    match reply {
        Ok(json) => Ok(read(&json)),
        Err(json) => Err(query_error(&json)),
    }
}

/// The error of a load from its JSON.
pub(crate) fn load_error(json: &str) -> LoadError {
    let error = read::<ErrorReply>(json).error;
    match error.kind.as_str() {
        "io" => LoadError::Io(error.message),
        "no_top_level" => LoadError::NoTopLevel(error.message),
        _ => panic!("{}", error.message),
    }
}

/// The error of a query from its JSON. A bug of the engine (the kind
/// `internal`) is a panic, with the engine's message.
fn query_error(json: &str) -> QueryError {
    let error = read::<ErrorReply>(json).error;
    match error.kind.as_str() {
        "not_found" => QueryError::NotFound {
            what: error.what,
            name: error.name,
            suggestions: error.suggestions,
        },
        "bad_argument" => QueryError::BadArgument(error.message),
        "source_changed" => QueryError::SourceChanged(error.message),
        "source_unreadable" => QueryError::SourceUnreadable(error.message),
        "over_limit" => QueryError::OverLimit(error.message),
        _ => panic!("{}", error.message),
    }
}

#[derive(Deserialize)]
struct ErrorReply {
    error: ErrorBody,
}

#[derive(Deserialize)]
struct ErrorBody {
    kind: String,
    message: String,
    suggestions: Vec<String>,
    #[serde(default)]
    what: String,
    #[serde(default)]
    name: String,
}

/// `json` as a `T`. The engine and this crate are built together, so a
/// text that is not a `T` is a bug of one of them.
fn read<T: DeserializeOwned>(json: &str) -> T {
    serde_json::from_str(json)
        .unwrap_or_else(|e| panic!("the engine's JSON is not what this crate reads: {e}"))
}

/// A diagnostic as the engine writes it.
#[derive(Deserialize)]
struct DiagnosticText {
    level: Level,
    code: String,
    message: String,
    loc: Option<Loc>,
}

impl<'de> Deserialize<'de> for Diagnostic {
    fn deserialize<D: Deserializer<'de>>(json: D) -> Result<Self, D::Error> {
        let text = DiagnosticText::deserialize(json)?;
        Ok(Diagnostic {
            level: text.level,
            code: static_code(text.code),
            message: text.message,
            loc: text.loc,
        })
    }
}

/// `code` for the life of the process. The codes are a small fixed set
/// of names, which the API gives as `&'static str`: each one is kept
/// once.
fn static_code(code: String) -> &'static str {
    static CODES: Mutex<BTreeSet<&'static str>> = Mutex::new(BTreeSet::new());
    let mut codes = CODES.lock().unwrap_or_else(|e| e.into_inner());
    if let Some(kept) = codes.get(code.as_str()) {
        return kept;
    }
    let kept: &'static str = code.leak();
    codes.insert(kept);
    kept
}
