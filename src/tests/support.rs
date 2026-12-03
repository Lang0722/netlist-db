//! What the tests of this crate share: a logger, temporary folders, the
//! comparison of numbers, and the include limit of the tests.
use crate::{AST, Files, Parsed, parser::IncludeLimits};
use std::path::PathBuf;

/// Prints each log line of the library on stdout: its level, its target and
/// its message
// (a copy of the logger of `examples/parser_multi.rs`: an example cannot use
// the test support, and the library exports no logger)
#[cfg(not(feature = "tracing"))]
struct Messages;

#[cfg(not(feature = "tracing"))]
impl log::Log for Messages {
    fn enabled(&self, _: &log::Metadata<'_>) -> bool {
        true
    }
    fn log(&self, record: &log::Record<'_>) {
        let (level, target) = (record.level(), record.target());
        println!("{level:<5} [{target}] {}", record.args());
    }
    fn flush(&self) {}
}

/// Sends the log of a test to the terminal, every level (once per process;
/// later calls do nothing)
pub(crate) fn init_logger() {
    #[cfg(not(feature = "tracing"))]
    if log::set_logger(&Messages).is_ok() {
        log::set_max_level(log::LevelFilter::Trace);
    }
    #[cfg(feature = "tracing")]
    {
        let subscriber = tracing_subscriber::FmtSubscriber::builder()
            .with_max_level(tracing::Level::DEBUG)
            .with_target(false)
            .with_file(true)
            .with_line_number(true)
            .finish();
        _ = tracing::subscriber::set_global_default(subscriber);
    }
}

/// A unique temporary directory, removed on drop.
pub(crate) struct TempDir(pub(crate) PathBuf);

impl TempDir {
    pub(crate) fn new(name: &str) -> Self {
        use std::sync::atomic::{AtomicUsize, Ordering};
        static COUNTER: AtomicUsize = AtomicUsize::new(0);
        let dir = std::env::temp_dir().join(format!(
            "netlist-db-test-{}-{}-{name}",
            std::process::id(),
            COUNTER.fetch_add(1, Ordering::Relaxed)
        ));
        std::fs::create_dir_all(&dir).unwrap();
        Self(dir)
    }
    pub(crate) fn write(&self, name: &str, content: &str) -> PathBuf {
        self.write_bytes(name, content.as_bytes())
    }
    pub(crate) fn write_bytes(&self, name: &str, content: &[u8]) -> PathBuf {
        let path = self.0.join(name);
        std::fs::create_dir_all(path.parent().unwrap()).unwrap();
        std::fs::write(&path, content).unwrap();
        path
    }
}

impl Drop for TempDir {
    fn drop(&mut self) {
        _ = std::fs::remove_dir_all(&self.0);
    }
}

/// Whether `a` and `b` are equal, or differ by at most 1e-12 of the larger one
pub(crate) fn close(a: f64, b: f64) -> bool {
    a == b || (a - b).abs() <= 1e-12 * a.abs().max(b.abs())
}

/// Whether `actual` differs from `expected` by at most 1e-12 of `expected`
/// (1e-42 when `expected` is 0)
pub(crate) fn close_12(actual: f64, expected: f64) -> bool {
    (actual - expected).abs() <= 1e-12 * expected.abs().max(1e-30)
}

/// Whether `actual` differs from `expected` by at most 1e-9 of `expected`
pub(crate) fn close_9(actual: f64, expected: f64) -> bool {
    (actual - expected).abs() <= 1e-9 * expected.abs()
}

/// The room past 16 copies of every file that a test gives the includes: 1 MiB,
/// so that a test of the limit does not expand 1 GiB of text
const TEST_INCLUDE_ROOM: usize = 1 << 20;

/// [`Files::build`] with [`TEST_INCLUDE_ROOM`] in place of its 1 GiB of room
pub(crate) fn build_with_test_room(files: &Files, parsed: Parsed) -> (AST<'_>, bool) {
    files.build_with_limits(
        parsed,
        IncludeLimits::with_room(files.total_len(), TEST_INCLUDE_ROOM),
    )
}
