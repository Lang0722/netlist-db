//! A caveat of one kind that counts the others of its kind ([`Capped`]):
//! the path caveats and those of the net queries.

/// The first caveat of one kind, and the number of the others.
pub(crate) struct Capped {
    first: Option<String>,
    more: usize,
    what: &'static str,
}

impl Capped {
    pub(crate) fn new(what: &'static str) -> Self {
        Capped {
            first: None,
            more: 0,
            what,
        }
    }

    pub(crate) fn add(&mut self, text: impl FnOnce() -> String) {
        if self.first.is_none() {
            self.first = Some(text());
        } else {
            self.more += 1;
        }
    }

    pub(crate) fn done(self) -> Option<String> {
        let mut first = self.first?;
        match self.more {
            0 => {}
            1 => first.push_str(&format!(
                " (1 more {} on the path has the same problem)",
                self.what
            )),
            m => first.push_str(&format!(
                " ({m} more {}s on the path have the same problem)",
                self.what
            )),
        }
        Some(first)
    }
}
