//! [`AppendOnly`]: a list that grows through a shared reference and never
//! moves or drops an item while it lives, so a reference to an item lives
//! as long as the list. Its users: the names that a query adds after the
//! load (`crate::intern`, [`crate::intern::Interner::add_later`]) and the
//! elements that queries read again from a file (`crate::model`, module
//! `on_demand`), which both grow through `&Netlist`.
//!
//! Soundness: an item is written once, by the call to
//! [`AppendOnly::push`] that took its index (`fetch_add` gives each index
//! to one call), into a `OnceLock` that is never reset, in a segment that
//! is never freed while the list lives; so a `&T` from [`AppendOnly::get`]
//! stays valid, and a reader sees an item only once it is written (`get`
//! gives `None` before). The `len` is the number of indices taken, which
//! can count an item that its push has not written yet.

use std::sync::{
    OnceLock,
    atomic::{AtomicUsize, Ordering},
};

/// The items of the first segment; segment `k` holds `FIRST << k`.
const FIRST: usize = 8;

/// The segments: room for `FIRST * (2^SEGMENTS - 1)` items.
const SEGMENTS: usize = 40;

/// An append-only list (see the module doc).
pub(crate) struct AppendOnly<T> {
    segments: [OnceLock<Box<[OnceLock<T>]>>; SEGMENTS],
    next: AtomicUsize,
}

impl<T> Default for AppendOnly<T> {
    fn default() -> Self {
        AppendOnly {
            segments: std::array::from_fn(|_| OnceLock::new()),
            next: AtomicUsize::new(0),
        }
    }
}

impl<T> std::fmt::Debug for AppendOnly<T> {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        write!(f, "AppendOnly({} items)", self.len())
    }
}

/// The segment of item `i`, and its place there.
fn locate(i: usize) -> (usize, usize) {
    let seg = (i / FIRST + 1).ilog2() as usize;
    (seg, i - FIRST * ((1 << seg) - 1))
}

impl<T> AppendOnly<T> {
    /// Adds `item`, and gives its index.
    pub(crate) fn push(&self, item: T) -> usize {
        let i = self.next.fetch_add(1, Ordering::Relaxed);
        let (seg, at) = locate(i);
        let segment =
            self.segments[seg].get_or_init(|| (0..FIRST << seg).map(|_| OnceLock::new()).collect());
        // the index is this call's own
        _ = segment[at].set(item);
        i
    }

    /// Item `i`, once it is added.
    pub(crate) fn get(&self, i: usize) -> Option<&T> {
        let (seg, at) = locate(i);
        self.segments.get(seg)?.get()?.get(at)?.get()
    }

    /// The number of items added.
    pub(crate) fn len(&self) -> usize {
        self.next.load(Ordering::Relaxed)
    }
}

#[cfg(test)]
mod tests {
    use super::{AppendOnly, locate};

    #[test]
    fn segments_and_items() {
        assert_eq!(locate(0), (0, 0));
        assert_eq!(locate(7), (0, 7));
        assert_eq!(locate(8), (1, 0));
        assert_eq!(locate(23), (1, 15));
        assert_eq!(locate(24), (2, 0));
        let a = AppendOnly::default();
        let first: Vec<&str> = (0..100)
            .map(|k| a.get(a.push(format!("{k}"))).unwrap().as_str())
            .collect();
        assert_eq!(first[99], "99");
        assert_eq!(a.get(50).map(String::as_str), Some("50"));
        assert!(a.get(100).is_none());
        assert_eq!(a.len(), 100);
    }
}
