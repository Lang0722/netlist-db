//! The limits on includes: how many files are open at one time, how long a
//! chain of includes is followed, and how much text a walk that follows the
//! include lines may take in.

/// The longest chain of includes that is followed. The walks that follow includes
/// recurse. HSPICE reads a chain of 1000 files (deck `i_chain_1000`), and a real deck
/// has a short chain.
pub const MAX_INCLUDE_DEPTH: usize = 1100;

/// How many files are open at one time
pub(in crate::parser) const MAX_OPEN_FILES: usize = 64;

/// What a walk does at an include line
pub enum IncludeStep {
    Follow,
    /// It skips the include, with this message.
    Skip(String),
    /// It skips the include, and an earlier message said why.
    SkipQuietly,
}

/// The limits of a walk that follows the include lines, and each copy of a file
/// that it read: files that each include the next one twice expand to 2^n copies.
pub struct IncludeLimits {
    /// How much text the walk can still take in. `None`: past the limit.
    room: Option<usize>,
}

impl IncludeLimits {
    /// The room past 16 copies of every file that [`IncludeLimits::new`] gives
    const ROOM: usize = 1 << 30;

    /// The limits of a walk of files of `total` bytes (each file counted once):
    /// 16 copies of every file and 1 GiB more
    pub fn new(total: usize) -> Self {
        Self::with_room(total, Self::ROOM)
    }

    /// The limits of a walk of files of `total` bytes (each file counted once):
    /// 16 copies of every file and `room` bytes more
    pub fn with_room(total: usize, room: usize) -> Self {
        Self {
            room: Some(total.saturating_mul(16).saturating_add(room)),
        }
    }

    /// The step at an include of a file of `size` bytes, with `depth` files in the
    /// chain of includes above it
    pub fn step(&mut self, depth: usize, size: usize) -> IncludeStep {
        let Some(room) = self.room else {
            return IncludeStep::SkipQuietly;
        };
        if depth >= MAX_INCLUDE_DEPTH {
            return IncludeStep::Skip(format!(
                "more than {MAX_INCLUDE_DEPTH} files in a chain of includes: this include is \
                 skipped"
            ));
        }
        self.room = room.checked_sub(size);
        if self.room.is_none() {
            return IncludeStep::Skip(
                "the includes expand to too much text (a file that includes others twice?): \
                 this include and all later ones are skipped"
                    .to_owned(),
            );
        }
        IncludeStep::Follow
    }
}
