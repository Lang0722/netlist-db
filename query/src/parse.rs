//! Runs the parser of `netlist-db` ([`run_parser`]) on a tokio
//! current-thread runtime of its own, for the load and for a line that a
//! query reads again (see `crate::dspf`).

use crate::api::LoadError;
use netlist_db::{FileId, Files, ParseOptions, Parsed, parser::parse_top_multi_with};

/// Parses the top file `file_id` with `popts`. Inside a runtime (where
/// `block_on` panics) it runs on a thread of its own.
pub(crate) fn run_parser(
    file_id: FileId,
    popts: &ParseOptions,
) -> Result<(Parsed, Files), LoadError> {
    let run = move || {
        let rt = tokio::runtime::Builder::new_current_thread()
            .enable_all()
            .build()
            .map_err(|e| LoadError::Io(format!("cannot start the parser: {e}")))?;
        Ok(rt.block_on(parse_top_multi_with(std::iter::once(file_id), popts)))
    };
    if tokio::runtime::Handle::try_current().is_ok() {
        std::thread::scope(|s| s.spawn(run).join())
            .unwrap_or_else(|panic| std::panic::resume_unwind(panic))
    } else {
        run()
    }
}
