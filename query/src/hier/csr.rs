//! Lists in compressed rows ([`Csr`]), and lists of definitions by name
//! ([`ByName`]): the tables of the analysis that hold one list for each
//! definition or name in two flat vectors.

use crate::{intern::Sym, model::DefId, names::FxMap};

/// Lists in compressed rows: row `r` is `items[start[r]..start[r + 1]]`.
pub(super) struct Csr<T> {
    start: Vec<u32>,
    items: Vec<T>,
}

impl<T: Copy> Csr<T> {
    /// An empty table of room for `rows` rows, to be built a row at a time
    /// with [`Csr::push`] and [`Csr::end_row`].
    pub(super) fn new(rows: usize) -> Self {
        let mut start = Vec::with_capacity(rows + 1);
        start.push(0);
        Csr {
            start,
            items: Vec::new(),
        }
    }

    /// Adds `item` to the row being built.
    pub(super) fn push(&mut self, item: T) {
        self.items.push(item);
    }

    /// Ends the row being built.
    pub(super) fn end_row(&mut self) {
        self.start.push(self.items.len() as u32);
    }

    /// Rows of `counts[r + 1]` items each (`counts[0]` is 0), all `fill`
    /// until [`CsrFill::put`] writes them.
    pub(super) fn with_counts(counts: Vec<u32>, fill: T) -> CsrFill<T> {
        let mut start = counts;
        for r in 1..start.len() {
            start[r] += start[r - 1];
        }
        CsrFill {
            next: start.clone(),
            csr: Csr {
                items: vec![fill; start[start.len() - 1] as usize],
                start,
            },
        }
    }

    /// Row `r`.
    pub(super) fn row(&self, r: usize) -> &[T] {
        &self.items[self.range(r)]
    }

    /// The places of row `r` in [`Csr::items`].
    pub(super) fn range(&self, r: usize) -> std::ops::Range<usize> {
        self.start[r] as usize..self.start[r + 1] as usize
    }

    /// The number of rows.
    pub(super) fn rows(&self) -> usize {
        self.start.len() - 1
    }

    /// The items of all rows, row by row.
    pub(super) fn items(&self) -> &[T] {
        &self.items
    }
}

/// A [`Csr`] whose rows are being written.
pub(super) struct CsrFill<T> {
    csr: Csr<T>,
    /// The next place of each row.
    next: Vec<u32>,
}

impl<T: Copy> CsrFill<T> {
    /// Writes `item` at the next place of row `r`.
    pub(super) fn put(&mut self, r: usize, item: T) {
        let at = &mut self.next[r];
        self.csr.items[*at as usize] = item;
        *at += 1;
    }

    pub(super) fn done(self) -> Csr<T> {
        self.csr
    }
}

/// Lists of definitions by name.
pub(super) struct ByName {
    /// The row of each name.
    row: FxMap<Sym, u32>,
    defs: Csr<DefId>,
}

impl ByName {
    /// The lists of the (name, definition) pairs of `pairs` (read twice),
    /// each in the order of `pairs`.
    pub(super) fn new<I: Iterator<Item = (Sym, DefId)>>(pairs: impl Fn() -> I) -> ByName {
        let mut row: FxMap<Sym, u32> = FxMap::default();
        let mut counts: Vec<u32> = vec![0];
        for (name, _) in pairs() {
            let r = *row.entry(name).or_insert_with(|| {
                counts.push(0);
                counts.len() as u32 - 2
            });
            counts[r as usize + 1] += 1;
        }
        let mut defs = Csr::with_counts(counts, DefId(0));
        for (name, def) in pairs() {
            defs.put(row[&name] as usize, def);
        }
        ByName {
            row,
            defs: defs.done(),
        }
    }

    /// The definitions of `name` (empty when it has none).
    pub(super) fn get(&self, name: Sym) -> &[DefId] {
        match self.row.get(&name) {
            Some(&r) => self.defs.row(r as usize),
            None => &[],
        }
    }

    pub(super) fn contains(&self, name: Sym) -> bool {
        self.row.contains_key(&name)
    }

    /// The names that have a list.
    pub(super) fn names(&self) -> impl Iterator<Item = Sym> + '_ {
        self.row.keys().copied()
    }

    /// The definitions of all names.
    pub(super) fn all(&self) -> &[DefId] {
        self.defs.items()
    }

    pub(super) fn is_empty(&self) -> bool {
        self.defs.items().is_empty()
    }
}
