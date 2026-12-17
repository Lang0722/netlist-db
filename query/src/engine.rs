//! The C++ engine behind this crate (`../src`, compiled by `build.rs`),
//! through its C header `../include/spice/query.h`.
//!
//! [`Deck`] is a loaded deck. Each query gives the JSON text that the
//! engine writes: a caller that hands the answers on as JSON (the Python
//! binding) takes it as it is, and [`crate::Netlist`] reads it into the
//! types of the answers.

use crate::{LoadOptions, Page, SupplyText, TitleLine};
use std::{
    any::Any,
    ffi::{CStr, c_char, c_void},
    panic::{AssertUnwindSafe, catch_unwind},
    path::{Path, PathBuf},
    ptr::{self, NonNull},
    sync::Arc,
};

/// The JSON of the answer of a query, or (`Err`) the JSON of its error:
/// `{"error": {"kind", "message", "suggestions"}}`, where the kind is
/// `not_found` (then with `what` and `name`), `bad_argument`,
/// `source_changed`, `source_unreadable`, `over_limit`, or `internal` for
/// a bug of the engine.
pub type Reply = Result<String, String>;

/// The declarations of `../include/spice/query.h`.
pub(crate) mod ffi {
    use std::ffi::{c_char, c_int, c_void};

    /// `spice_str`: a text of the caller; a null `text` is an argument
    /// that is left out.
    #[repr(C)]
    #[derive(Clone, Copy)]
    pub struct Str {
        pub text: *const c_char,
        pub size: usize,
    }

    #[repr(C)]
    pub struct LibOverride {
        pub file: Str,
        pub from: Str,
        pub to: Str,
    }

    pub type Supply = unsafe extern "C" fn(*mut c_void, Str, *mut Supplied) -> bool;

    #[repr(C)]
    pub struct LoadOptions {
        pub path: Str,
        pub top: Str,
        pub lib_overrides: *const LibOverride,
        pub lib_override_count: usize,
        pub title_line: c_int,
        pub supply: Option<Supply>,
        pub supply_context: *mut c_void,
    }

    #[repr(C)]
    pub struct Page {
        pub limit: usize,
        pub cursor: Str,
    }

    /// `spice_deck`
    pub enum Deck {}
    /// `spice_supplied`
    pub enum Supplied {}

    unsafe extern "C" {
        pub fn spice_supplied_bytes(supplied: *mut Supplied, bytes: Str);
        pub fn spice_supplied_error(supplied: *mut Supplied, message: Str);
        pub fn spice_load(options: *const LoadOptions, error: *mut *mut c_char) -> *mut Deck;
        pub fn spice_free_deck(deck: *mut Deck);
        pub fn spice_free_text(text: *mut c_char);

        pub fn spice_summary(deck: *const Deck, answer: *mut *mut c_char) -> bool;
        pub fn spice_diagnostics(
            deck: *const Deck,
            level: Str,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_list_subckts(
            deck: *const Deck,
            filter: Str,
            sort: Str,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_subckt_info(
            deck: *const Deck,
            name: Str,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_subckt_text(
            deck: *const Deck,
            name: Str,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_instances_of(
            deck: *const Deck,
            name: Str,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_element_info(deck: *const Deck, path: Str, answer: *mut *mut c_char) -> bool;
        pub fn spice_resolve_param(
            deck: *const Deck,
            scope_path: Str,
            name: Str,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_resolve_element(
            deck: *const Deck,
            path: Str,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_resolve_model(
            deck: *const Deck,
            path: Str,
            names: *const Str,
            name_count: usize,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_net_info(
            deck: *const Deck,
            scope_path: Str,
            net: Str,
            view: Str,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
        pub fn spice_trace_net(
            deck: *const Deck,
            scope_path: Str,
            net: Str,
            direction: Str,
            depth: u32,
            page: Page,
            answer: *mut *mut c_char,
        ) -> bool;
    }
}

/// `text` as an argument of the engine, which reads it during the call.
pub(crate) fn arg(text: &str) -> ffi::Str {
    bytes_arg(text.as_bytes())
}

pub(crate) fn bytes_arg(bytes: &[u8]) -> ffi::Str {
    ffi::Str {
        text: bytes.as_ptr().cast(),
        size: bytes.len(),
    }
}

/// `path` as an argument: its bytes as the operating system has them.
pub(crate) fn path_arg(path: &Path) -> ffi::Str {
    bytes_arg(path.as_os_str().as_encoded_bytes())
}

/// `text` as an argument that `None` leaves out.
pub(crate) fn optional(text: Option<&str>) -> ffi::Str {
    text.map_or(
        ffi::Str {
            text: ptr::null(),
            size: 0,
        },
        arg,
    )
}

fn page_arg(page: &Page) -> ffi::Page {
    ffi::Page {
        limit: page.limit,
        cursor: optional(page.cursor.as_deref()),
    }
}

/// The text `json` that the engine gave, which is freed. `None` when the
/// engine had no memory for it.
pub(crate) fn take_text(json: *mut c_char) -> Option<String> {
    if json.is_null() {
        return None;
    }
    // SAFETY: the engine gives a text that ends with a NUL, and it is
    // freed once, here.
    unsafe {
        let text = CStr::from_ptr(json).to_string_lossy().into_owned();
        ffi::spice_free_text(json);
        Some(text)
    }
}

/// The reply for a text that the engine could not give.
fn no_memory() -> String {
    r#"{"error":{"kind":"internal","message":"internal error: no memory for the answer","suggestions":[]}}"#
        .to_owned()
}

/// The path that the engine writes as `path`.
pub(crate) fn path_of(path: ffi::Str) -> PathBuf {
    // SAFETY: the engine gives `size` bytes at `text` for the call.
    let bytes = unsafe { std::slice::from_raw_parts(path.text.cast::<u8>(), path.size) };
    #[cfg(unix)]
    {
        use std::os::unix::ffi::OsStrExt;
        PathBuf::from(std::ffi::OsStr::from_bytes(bytes))
    }
    #[cfg(not(unix))]
    {
        PathBuf::from(String::from_utf8_lossy(bytes).into_owned())
    }
}

/// `spice_supply` over a [`SupplyText`], which `context` points to.
pub(crate) unsafe extern "C" fn supply(
    context: *mut c_void,
    path: ffi::Str,
    supplied: *mut ffi::Supplied,
) -> bool {
    // SAFETY: a load gives its `SupplyText` as the context, and it
    // outlives the load.
    let texts = unsafe { &*context.cast::<SupplyText>() };
    let path = path_of(path);
    // (a panic must not cross into the engine)
    let text = catch_unwind(AssertUnwindSafe(|| (texts.0)(&path)))
        .unwrap_or_else(|_| Some(Err(std::io::Error::other("the supplier of texts panicked"))));
    // SAFETY: `supplied` is the place that the engine gave for this call,
    // and it copies what it is given.
    unsafe {
        match text {
            None => return false,
            Some(Ok(text)) => ffi::spice_supplied_bytes(supplied, arg(&text)),
            Some(Err(e)) => ffi::spice_supplied_error(supplied, arg(&e.to_string())),
        }
    }
    true
}

/// A deck that the engine loaded. It is not changed by a query, so it
/// serves many queries, from several threads at once.
pub struct Deck {
    deck: NonNull<ffi::Deck>,
    /// What owns the deck when this does not: it is kept alive while the
    /// deck is used, and frees it.
    owner: Option<Arc<dyn Any + Send + Sync>>,
}

// SAFETY: the engine reads a loaded deck without changing it (what a
// query makes on first use is made under a lock), and frees it from any
// thread.
unsafe impl Send for Deck {}
// SAFETY: as above.
unsafe impl Sync for Deck {}

impl Drop for Deck {
    fn drop(&mut self) {
        if self.owner.is_none() {
            // SAFETY: the deck is one of the engine that this owns, and
            // is freed once.
            unsafe { ffi::spice_free_deck(self.deck.as_ptr()) }
        }
    }
}

impl std::fmt::Debug for Deck {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        f.write_str("Deck")
    }
}

impl Deck {
    /// Loads the deck of `opts`, with `texts` in place of files (see
    /// [`crate::Netlist::load_with_texts`]). `Err`: the JSON of the error,
    /// of the kind `io` or `no_top_level`.
    pub(crate) fn load(opts: &LoadOptions, texts: Option<&SupplyText>) -> Result<Deck, String> {
        let overrides: Vec<ffi::LibOverride> = opts
            .lib_override
            .iter()
            .map(|o| ffi::LibOverride {
                file: path_arg(&o.file),
                from: arg(&o.from),
                to: arg(&o.to),
            })
            .collect();
        let options = ffi::LoadOptions {
            path: path_arg(&opts.path),
            top: optional(opts.top.as_deref()),
            lib_overrides: overrides.as_ptr(),
            lib_override_count: overrides.len(),
            title_line: match opts.title_line {
                TitleLine::NotDot => 0,
                TitleLine::Auto => 1,
                TitleLine::Yes => 2,
                TitleLine::No => 3,
            },
            supply: texts.map(|_| supply as ffi::Supply),
            supply_context: texts.map_or(ptr::null_mut(), |t| ptr::from_ref(t).cast_mut().cast()),
        };
        let mut error = ptr::null_mut();
        // SAFETY: the options point to `opts`, `overrides` and `texts`,
        // which live until the load returns.
        let deck = unsafe { ffi::spice_load(&options, &mut error) };
        match NonNull::new(deck) {
            Some(deck) => Ok(Deck { deck, owner: None }),
            None => Err(take_text(error).unwrap_or_else(no_memory)),
        }
    }

    /// The deck `deck` of the engine, which this frees.
    ///
    /// # Safety
    /// `deck` is a live deck of the engine that nothing else frees.
    pub(crate) unsafe fn owned(deck: NonNull<ffi::Deck>) -> Deck {
        Deck { deck, owner: None }
    }

    /// The deck `deck` of the engine, which `owner` owns.
    ///
    /// # Safety
    /// `deck` lives as long as `owner`.
    pub(crate) unsafe fn borrowed(
        deck: NonNull<ffi::Deck>,
        owner: Arc<dyn Any + Send + Sync>,
    ) -> Deck {
        Deck {
            deck,
            owner: Some(owner),
        }
    }

    /// Asks one query: `ask` calls the function of the engine with the
    /// deck and the place for its answer.
    fn ask(&self, ask: impl FnOnce(*const ffi::Deck, *mut *mut c_char) -> bool) -> Reply {
        let mut json = ptr::null_mut();
        let answered = ask(self.deck.as_ptr(), &mut json);
        match take_text(json) {
            Some(text) if answered => Ok(text),
            Some(text) => Err(text),
            None => Err(no_memory()),
        }
    }

    // SAFETY, for each query below: the deck is live, the arguments are
    // texts of the caller that live until the call returns, and `answer`
    // is the place that `ask` gives.

    /// See [`crate::Netlist::summary`].
    pub fn summary(&self) -> Reply {
        self.ask(|deck, answer| unsafe { ffi::spice_summary(deck, answer) })
    }

    /// See [`crate::Netlist::diagnostics`]. `level`: `error`, `warning`
    /// or `info`.
    pub fn diagnostics(&self, level: Option<&str>, page: &Page) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_diagnostics(deck, optional(level), page_arg(page), answer)
        })
    }

    /// See [`crate::Netlist::list_subckts`]. `sort`: `name`, `copies` or
    /// `devices`.
    pub fn list_subckts(&self, filter: Option<&str>, sort: &str, page: &Page) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_list_subckts(deck, optional(filter), arg(sort), page_arg(page), answer)
        })
    }

    /// See [`crate::Netlist::subckt_info`].
    pub fn subckt_info(&self, name: &str, page: &Page) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_subckt_info(deck, arg(name), page_arg(page), answer)
        })
    }

    /// See [`crate::Netlist::subckt_text`].
    pub fn subckt_text(&self, name: &str, page: &Page) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_subckt_text(deck, arg(name), page_arg(page), answer)
        })
    }

    /// See [`crate::Netlist::instances_of`].
    pub fn instances_of(&self, name: &str, page: &Page) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_instances_of(deck, arg(name), page_arg(page), answer)
        })
    }

    /// See [`crate::Netlist::element_info`].
    pub fn element_info(&self, path: &str) -> Reply {
        self.ask(|deck, answer| unsafe { ffi::spice_element_info(deck, arg(path), answer) })
    }

    /// See [`crate::Netlist::resolve_param`].
    pub fn resolve_param(&self, scope_path: &str, name: &str) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_resolve_param(deck, arg(scope_path), arg(name), answer)
        })
    }

    /// See [`crate::Netlist::resolve_element`].
    pub fn resolve_element(&self, path: &str) -> Reply {
        self.ask(|deck, answer| unsafe { ffi::spice_resolve_element(deck, arg(path), answer) })
    }

    /// See [`crate::Netlist::resolve_model`].
    pub fn resolve_model(&self, path: &str, names: &[&str], page: &Page) -> Reply {
        let names: Vec<ffi::Str> = names.iter().map(|name| arg(name)).collect();
        self.ask(|deck, answer| unsafe {
            ffi::spice_resolve_model(
                deck,
                arg(path),
                names.as_ptr(),
                names.len(),
                page_arg(page),
                answer,
            )
        })
    }

    /// See [`crate::Netlist::net_info`]. `view`: `logical` or `physical`.
    pub fn net_info(&self, scope_path: &str, net: &str, view: &str, page: &Page) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_net_info(
                deck,
                arg(scope_path),
                arg(net),
                arg(view),
                page_arg(page),
                answer,
            )
        })
    }

    /// See [`crate::Netlist::trace_net`]. `direction`: `down`, `up` or
    /// `both`.
    pub fn trace_net(
        &self,
        scope_path: &str,
        net: &str,
        direction: &str,
        depth: u32,
        page: &Page,
    ) -> Reply {
        self.ask(|deck, answer| unsafe {
            ffi::spice_trace_net(
                deck,
                arg(scope_path),
                arg(net),
                arg(direction),
                depth,
                page_arg(page),
                answer,
            )
        })
    }
}
