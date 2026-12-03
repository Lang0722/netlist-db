//! The colors of the log lines of the diagnostics: the ANSI codes of their
//! three styles, and whether the environment asks for colors.
use std::{
    env,
    io::{self, IsTerminal as _},
    sync::LazyLock,
};

/// The ANSI codes that turn a text style on and off
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(super) struct Style {
    on: &'static str,
    off: &'static str,
}

impl Style {
    /// No codes at all
    const PLAIN: Self = Self { on: "", off: "" };
    const LIGHT_MAGENTA: Self = Self::with("\x1b[95m");
    const BOLD_LIGHT_MAGENTA: Self = Self::with("\x1b[1;95m");
    const BOLD_LIGHT_RED: Self = Self::with("\x1b[1;91m");

    /// The style that `on` turns on, and that a reset turns off
    const fn with(on: &'static str) -> Self {
        Self { on, off: "\x1b[0m" }
    }
    /// The codes before a text in this style
    pub(super) fn prefix(self) -> &'static str {
        self.on
    }
    /// The codes after a text in this style
    pub(super) fn suffix(self) -> &'static str {
        self.off
    }
}

/// The styles of a log line: its message, its label, and the marker under
/// the column of the diagnostic
#[derive(Debug, Clone, Copy)]
pub(super) struct Styles {
    pub(super) msg: Style,
    pub(super) typ: Style,
    pub(super) err: Style,
}

impl Styles {
    /// No colors
    pub(super) fn plain() -> Self {
        Self {
            msg: Style::PLAIN,
            typ: Style::PLAIN,
            err: Style::PLAIN,
        }
    }
    /// Light magenta, bold light magenta and bold light red
    pub(super) fn colored() -> Self {
        Self {
            msg: Style::LIGHT_MAGENTA,
            typ: Style::BOLD_LIGHT_MAGENTA,
            err: Style::BOLD_LIGHT_RED,
        }
    }
    /// Colors when the environment asks for them (see [`colors_wanted`]).
    /// The environment is read once, by the first log line.
    pub(super) fn current() -> Self {
        static COLORS: LazyLock<bool> =
            LazyLock::new(|| colors_wanted(|name| env::var(name).ok(), io::stdout().is_terminal()));
        if *COLORS {
            Self::colored()
        } else {
            Self::plain()
        }
    }
}

/// Whether log lines have colors, from the environment variables that `var`
/// reads (a variable that is not set, or not Unicode, is `None`) and from
/// whether stdout is a terminal: `CLICOLOR_FORCE` set and not `0` turns
/// colors on; else `NO_COLOR` set (to any value) turns them off; else they
/// are on when stdout is a terminal and `CLICOLOR` is not `0`.
fn colors_wanted(var: impl Fn(&str) -> Option<String>, stdout_is_terminal: bool) -> bool {
    let set = |name: &str| var(name).map(|value| value != "0");
    if set("CLICOLOR_FORCE") == Some(true) {
        true
    } else if set("NO_COLOR").is_some() {
        false
    } else {
        set("CLICOLOR").unwrap_or(true) && stdout_is_terminal
    }
}

#[cfg(test)]
mod tests {
    use super::{Styles, colors_wanted};

    /// Each rule of [`colors_wanted`], with stdout a terminal or not
    #[test]
    fn colors_from_the_environment() {
        let wanted = |vars: &[(&str, &str)], terminal: bool| {
            let var = |name: &str| {
                vars.iter()
                    .find(|(n, _)| *n == name)
                    .map(|(_, v)| (*v).to_owned())
            };
            colors_wanted(var, terminal)
        };
        // nothing set: a terminal has colors
        assert!(wanted(&[], true));
        assert!(!wanted(&[], false));
        // `CLICOLOR=0` turns them off; any other value leaves the terminal rule
        assert!(!wanted(&[("CLICOLOR", "0")], true));
        assert!(wanted(&[("CLICOLOR", "1")], true));
        assert!(!wanted(&[("CLICOLOR", "1")], false));
        // `NO_COLOR`, with any value (also `0` or empty), turns them off
        for value in ["1", "0", ""] {
            assert!(!wanted(&[("NO_COLOR", value)], true), "{value:?}");
        }
        // `CLICOLOR_FORCE` that is not `0` turns them on, before `NO_COLOR`
        for value in ["1", "yes", ""] {
            let vars = [
                ("CLICOLOR_FORCE", value),
                ("NO_COLOR", "1"),
                ("CLICOLOR", "0"),
            ];
            assert!(wanted(&vars, false), "{value:?}");
        }
        // `CLICOLOR_FORCE=0` is as if it were not set
        assert!(!wanted(&[("CLICOLOR_FORCE", "0")], false));
        assert!(wanted(&[("CLICOLOR_FORCE", "0")], true));
        assert!(!wanted(&[("CLICOLOR_FORCE", "0"), ("NO_COLOR", "1")], true));
    }

    /// The codes of the three styles
    #[test]
    fn style_codes() {
        let styles = Styles::colored();
        let codes = [styles.msg, styles.typ, styles.err].map(|s| (s.prefix(), s.suffix()));
        assert_eq!(
            codes,
            [
                ("\x1b[95m", "\x1b[0m"),
                ("\x1b[1;95m", "\x1b[0m"),
                ("\x1b[1;91m", "\x1b[0m"),
            ]
        );
        let plain = Styles::plain();
        for style in [plain.msg, plain.typ, plain.err] {
            assert_eq!((style.prefix(), style.suffix()), ("", ""));
        }
    }
}
