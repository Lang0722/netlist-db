//! The Python module `netlist_db.netlist_db`: a loaded netlist and its
//! queries. Each query returns the JSON string that the engine writes,
//! which `netlist_db/__init__.py` turns into a `dict`. A query error is a
//! JSON object `{"error": {"kind", "message", "suggestions"}}` (a name
//! that was not found has `what` and `name` beside them), never an
//! exception; only `load` raises (`OSError` when the top file cannot be
//! read, `ValueError` for a bad option, `RuntimeError` for a bug of the
//! engine). Every query releases the GIL.

use netlist_query::{LibOverride, LoadError, LoadOptions, Page, TitleLine, engine::Reply};
use pyo3::exceptions::{PyOSError, PyRuntimeError, PyValueError};
use pyo3::prelude::*;
use std::any::Any;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::path::PathBuf;

/// A loaded netlist.
#[pyclass(frozen, name = "Netlist", module = "netlist_db.netlist_db")]
struct Netlist {
    inner: netlist_query::Netlist,
}

/// The JSON of the error for an argument that Python can give and the
/// engine cannot take (a negative number).
fn bad_argument(message: String) -> String {
    serde_json::json!({
        "error": {"kind": "bad_argument", "message": message, "suggestions": []}
    })
    .to_string()
}

/// A page request; `Err`: the JSON of the error for a negative `limit`.
fn page(limit: i64, cursor: Option<String>) -> Result<Page, String> {
    match usize::try_from(limit) {
        Ok(limit) => Ok(Page { limit, cursor }),
        Err(_) => Err(bad_argument(format!("limit {limit} is negative"))),
    }
}

/// Asks query `f` without the GIL: the JSON of its answer or of its
/// error.
fn query(py: Python<'_>, f: impl FnOnce() -> Reply + Send) -> String {
    py.detach(f).unwrap_or_else(|error| error)
}

#[pymethods]
impl Netlist {
    /// An overview: files, definitions, the root, expanded totals,
    /// `parhier`, diagnostic counts, DSPF files.
    fn summary(&self, py: Python<'_>) -> String {
        query(py, || self.inner.engine().summary())
    }

    #[pyo3(signature = (level=None, limit=50, cursor=None))]
    fn diagnostics(
        &self,
        py: Python<'_>,
        level: Option<String>,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            let page = page(limit, cursor)?;
            self.inner.engine().diagnostics(level.as_deref(), &page)
        })
    }

    #[pyo3(signature = (filter=None, sort="name", limit=50, cursor=None))]
    fn list_subckts(
        &self,
        py: Python<'_>,
        filter: Option<String>,
        sort: &str,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            let page = page(limit, cursor)?;
            self.inner
                .engine()
                .list_subckts(filter.as_deref(), sort, &page)
        })
    }

    #[pyo3(signature = (name, limit=50, cursor=None))]
    fn subckt_info(
        &self,
        py: Python<'_>,
        name: &str,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            self.inner.engine().subckt_info(name, &page(limit, cursor)?)
        })
    }

    #[pyo3(signature = (name, limit=200, cursor=None))]
    fn subckt_text(
        &self,
        py: Python<'_>,
        name: &str,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            self.inner.engine().subckt_text(name, &page(limit, cursor)?)
        })
    }

    #[pyo3(signature = (name, limit=50, cursor=None))]
    fn instances_of(
        &self,
        py: Python<'_>,
        name: &str,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            self.inner
                .engine()
                .instances_of(name, &page(limit, cursor)?)
        })
    }

    fn element_info(&self, py: Python<'_>, path: &str) -> String {
        query(py, || self.inner.engine().element_info(path))
    }

    fn resolve_param(&self, py: Python<'_>, scope_path: &str, name: &str) -> String {
        query(py, || self.inner.engine().resolve_param(scope_path, name))
    }

    fn resolve_element(&self, py: Python<'_>, path: &str) -> String {
        query(py, || self.inner.engine().resolve_element(path))
    }

    #[pyo3(signature = (path, names=None, limit=50, cursor=None))]
    fn resolve_model(
        &self,
        py: Python<'_>,
        path: &str,
        names: Option<Vec<String>>,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            let names = names.unwrap_or_default();
            let names: Vec<&str> = names.iter().map(String::as_str).collect();
            self.inner
                .engine()
                .resolve_model(path, &names, &page(limit, cursor)?)
        })
    }

    #[pyo3(signature = (scope_path, net, view="logical", limit=50, cursor=None))]
    fn net_info(
        &self,
        py: Python<'_>,
        scope_path: &str,
        net: &str,
        view: &str,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            self.inner
                .engine()
                .net_info(scope_path, net, view, &page(limit, cursor)?)
        })
    }

    #[pyo3(signature = (scope_path, net, direction="down", depth=3, limit=50, cursor=None))]
    #[allow(clippy::too_many_arguments)]
    fn trace_net(
        &self,
        py: Python<'_>,
        scope_path: &str,
        net: &str,
        direction: &str,
        depth: i64,
        limit: i64,
        cursor: Option<String>,
    ) -> String {
        query(py, || {
            if depth < 0 {
                return Err(bad_argument(format!("depth {depth} is negative")));
            }
            // a depth past the `u32` range has no bound
            let depth = u32::try_from(depth).unwrap_or(u32::MAX);
            let page = page(limit, cursor)?;
            self.inner
                .engine()
                .trace_net(scope_path, net, direction, depth, &page)
        })
    }
}

/// The text of a panic payload.
fn panic_text(panic: &(dyn Any + Send)) -> &str {
    panic
        .downcast_ref::<&str>()
        .copied()
        .or_else(|| panic.downcast_ref::<String>().map(String::as_str))
        .unwrap_or("a panic")
}

/// Loads the deck `path`. `top`: the definition to use as the root of a
/// bare netlist. `lib_override`: `(file, from_section, to_section)`
/// triples. `title_line`: `auto`, `yes` or `no` (how line 1 is read).
#[pyfunction]
#[pyo3(signature = (path, top=None, lib_override=None, title_line="auto"))]
fn load(
    py: Python<'_>,
    path: PathBuf,
    top: Option<String>,
    lib_override: Option<Vec<(PathBuf, String, String)>>,
    title_line: &str,
) -> PyResult<Netlist> {
    let title_line = match title_line.trim().to_ascii_lowercase().as_str() {
        "auto" => TitleLine::Auto,
        "yes" => TitleLine::Yes,
        "no" => TitleLine::No,
        _ => {
            return Err(PyValueError::new_err(format!(
                "title_line `{title_line}` is not one of `auto`, `yes`, `no`"
            )));
        }
    };
    let opts = LoadOptions {
        top,
        lib_override: lib_override
            .unwrap_or_default()
            .into_iter()
            .map(|(file, from, to)| LibOverride { file, from, to })
            .collect(),
        title_line,
        ..LoadOptions::new(path)
    };
    match py.detach(|| catch_unwind(AssertUnwindSafe(|| netlist_query::Netlist::load(&opts)))) {
        Err(panic) => Err(PyRuntimeError::new_err(format!(
            "internal error while loading: {}",
            panic_text(panic.as_ref())
        ))),
        Ok(r) => match r {
            Ok(inner) => Ok(Netlist { inner }),
            Err(LoadError::Io(msg)) => Err(PyOSError::new_err(msg)),
            Err(e) => Err(PyValueError::new_err(e.to_string())),
        },
    }
}

#[pymodule]
fn netlist_db(m: &Bound<'_, PyModule>) -> PyResult<()> {
    m.add_function(wrap_pyfunction!(load, m)?)?;
    m.add_class::<Netlist>()?;
    Ok(())
}
