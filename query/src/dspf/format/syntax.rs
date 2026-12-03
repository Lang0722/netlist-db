//! The syntax of a DSPF line, as the reader reads it: the kind of a line
//! ([`Kind`]), the fields of its `*|` records, the words of an R or C
//! line and its value, and the header characters ([`Chars`]).

/// The hierarchy divider when the file sets none (`*|DIVIDER`).
pub(crate) const DEFAULT_DIVIDER: char = '/';

/// The delimiter between an instance and a pin name when the file sets
/// none (`*|DELIMITER`).
pub(crate) const DEFAULT_DELIMITER: char = ':';

/// The characters of a file.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) struct Chars {
    /// `*|DIVIDER`: between the levels of a hierarchical name.
    pub(crate) divider: char,
    /// `*|DELIMITER`: between an instance name and a pin name.
    pub(crate) delimiter: char,
}

impl Default for Chars {
    fn default() -> Self {
        Chars {
            divider: DEFAULT_DIVIDER,
            delimiter: DEFAULT_DELIMITER,
        }
    }
}

/// The kind of a line, as the reader reads it.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum Kind<'l> {
    Blank,
    /// A `*|` record: the text after `*|`.
    Record(&'l str),
    /// Another `*` line: it ends a block when it holds `Instance Section`.
    Comment {
        section: bool,
    },
    /// A `+` line.
    Plus,
    /// A `$` line.
    Dollar,
    /// A `.` line: its first word, and the line.
    Dot(&'l str, &'l str),
    /// An element line: its letter in lowercase, and the line.
    Element(char, &'l str),
}

impl<'l> Kind<'l> {
    /// The kind of `body`.
    pub(crate) fn of(body: &'l str) -> Self {
        let l = body.trim_start();
        let Some(first) = l.chars().next() else {
            return Kind::Blank;
        };
        if let Some(rec) = l.strip_prefix("*|") {
            Kind::Record(rec)
        } else if first == '*' {
            // StarRC and Calibre write `* Instance Section` before the
            // device lines, which can start with R or C
            Kind::Comment {
                section: has(l, "instance section"),
            }
        } else if first == '+' {
            Kind::Plus
        } else if first == '$' {
            Kind::Dollar
        } else if first == '.' {
            Kind::Dot(l.split_whitespace().next().unwrap_or(""), l)
        } else {
            Kind::Element(first.to_ascii_lowercase(), l)
        }
    }

    /// A statement for the parser (not a comment, a blank line or a `+`
    /// line).
    pub(crate) fn is_statement(self) -> bool {
        matches!(self, Kind::Dot(..) | Kind::Element(..))
    }

    /// An R or C line: its letter.
    pub(crate) fn rc_letter(self) -> Option<RcLetter> {
        match self {
            Kind::Element('r', _) => Some(RcLetter::R),
            Kind::Element('c', _) => Some(RcLetter::C),
            _ => None,
        }
    }
}

/// The letter of an R or C line.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum RcLetter {
    R,
    C,
}

/// `text` has `word` in it, in any letter case.
fn has(text: &str, word: &str) -> bool {
    text.as_bytes()
        .windows(word.len())
        .any(|w| w.eq_ignore_ascii_case(word.as_bytes()))
}

/// The `*|` records that the reader reads.
#[derive(Debug, Clone, Copy, PartialEq)]
pub(crate) enum Record<'r> {
    /// `*|NET <name> <total cap>`: starts a block.
    Net {
        name: &'r str,
        total_cap: Option<f64>,
    },
    /// `*|DIVIDER <c>` and `*|DELIMITER <c>`: header characters.
    Divider(char),
    Delimiter(char),
    /// `*|P`, `*|I` or `*|S`, with the text after the keyword.
    Node(NodeRecord, &'r str),
    /// Any other record (`*|DSPF`, `*|DESIGN`, a `*|NET` with no name).
    Other,
}

impl<'r> Record<'r> {
    /// The record whose text after `*|` is `rec`.
    pub(crate) fn of(rec: &'r str) -> Self {
        let end = rec
            .find(|c: char| c.is_whitespace() || c == '(')
            .unwrap_or(rec.len());
        let (kw, rest) = rec.split_at(end);
        let first_char = |default| rest.trim().chars().next().unwrap_or(default);
        if kw.eq_ignore_ascii_case("net") {
            let mut t = rest.split_whitespace();
            match t.next() {
                Some(name) => Record::Net {
                    name,
                    total_cap: t.next().and_then(plain_number),
                },
                None => Record::Other,
            }
        } else if kw.eq_ignore_ascii_case("divider") {
            Record::Divider(first_char(DEFAULT_DIVIDER))
        } else if kw.eq_ignore_ascii_case("delimiter") {
            Record::Delimiter(first_char(DEFAULT_DELIMITER))
        } else if kw.eq_ignore_ascii_case("p") {
            Record::Node(NodeRecord::P, rest)
        } else if kw.eq_ignore_ascii_case("i") {
            Record::Node(NodeRecord::I, rest)
        } else if kw.eq_ignore_ascii_case("s") {
            Record::Node(NodeRecord::S, rest)
        } else {
            Record::Other
        }
    }
}

/// A record of a block that names a node: `*|P`, `*|I` or `*|S`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum NodeRecord {
    P,
    I,
    S,
}

/// The first name of a `*|P`, `*|I` or `*|S` record (`rest` is after the
/// keyword).
pub(crate) fn record_node(rest: &str) -> Option<&str> {
    rest.trim_start()
        .trim_start_matches('(')
        .split(|c: char| c.is_whitespace() || c == ')')
        .find(|s| !s.is_empty())
}

/// The `*|I` record whose text after `*|I` is `rest`:
/// `(<instance><delimiter><pin> <instance> <pin> <type> …)`. The second and
/// third fields give the instance and the pin; a record with fewer fields
/// splits the first at its last `delimiter`.
pub(crate) fn inst_pin(rest: &str, delimiter: char) -> Option<(&str, &str)> {
    let mut fields = rest
        .trim_start()
        .trim_start_matches('(')
        .split(|c: char| c.is_whitespace() || c == ')')
        .filter(|s| !s.is_empty());
    let first = fields.next()?;
    let (instance, pin) = match (fields.next(), fields.next()) {
        (Some(i), Some(p)) => (i, p),
        _ => first.rsplit_once(delimiter)?,
    };
    (!instance.is_empty() && !pin.is_empty()).then_some((instance, pin))
}

/// The ports (in lowercase) among `words`, the words of a `.SUBCKT` line
/// after its name or of one of its `+` lines: the words before the first
/// `name=value`. `None` once a parameter is reached (no port follows).
pub(crate) fn ports_in<'w>(words: impl Iterator<Item = &'w str>, out: &mut Vec<String>) -> bool {
    for w in words {
        if w.contains('=') {
            return false;
        }
        out.push(w.to_ascii_lowercase());
    }
    true
}

/// A `.` word that ends a definition.
pub(crate) fn is_ends(word: &str) -> bool {
    word.eq_ignore_ascii_case(".ends") || word.eq_ignore_ascii_case(".eom")
}

/// A `.` word that starts a definition.
pub(crate) fn is_subckt(word: &str) -> bool {
    word.eq_ignore_ascii_case(".subckt") || word.eq_ignore_ascii_case(".macro")
}

/// The text before an inline `$` comment (a `$` at the start or after a
/// space).
fn before_comment(l: &str) -> &str {
    let b = l.as_bytes();
    match (0..b.len()).find(|&i| b[i] == b'$' && (i == 0 || b[i - 1].is_ascii_whitespace())) {
        Some(i) => &l[..i],
        None => l,
    }
}

/// The words of an R or C line before its `$` comment.
pub(crate) fn rc_words(l: &str) -> Vec<&str> {
    before_comment(l).split_whitespace().collect()
}

/// The name and the two nodes of an R or C line (before its `$` comment),
/// and the words after them.
pub(crate) struct RcWords<'l> {
    pub(crate) name: &'l str,
    pub(crate) nodes: [&'l str; 2],
    rest: std::str::SplitWhitespace<'l>,
}

impl<'l> RcWords<'l> {
    /// The words of `l`, when it has a name and two nodes.
    pub(crate) fn of(l: &'l str) -> Option<Self> {
        let mut words = before_comment(l).split_whitespace();
        let (name, a, z) = (words.next()?, words.next()?, words.next()?);
        Some(RcWords {
            name,
            nodes: [a, z],
            rest: words,
        })
    }

    /// The value of the line, as an element of letter `letter`: the word
    /// after `r=` (`c=`), else the first word that is no `name=value`
    /// (`R1 a b 10`, `R1 a b r=10`, `C1 a b '1f'`).
    pub(crate) fn value(self, letter: RcLetter) -> Option<f64> {
        let key = match letter {
            RcLetter::R => 'r',
            RcLetter::C => 'c',
        };
        let mut bare = None;
        for t in self.rest {
            match t.split_once('=') {
                Some((k, v))
                    if k.len() == 1 && k.starts_with(|c: char| c.eq_ignore_ascii_case(&key)) =>
                {
                    return plain_number(v);
                }
                Some(_) => {}
                None if bare.is_none() => bare = Some(t),
                None => {}
            }
        }
        bare.and_then(plain_number)
    }
}

/// The number that a value word `s` reads as (quotes removed), as the
/// parameter of the element reads it ([`crate::lower::whole_number`]):
/// an expression (`2*k`) is no number.
pub(crate) fn plain_number(s: &str) -> Option<f64> {
    crate::lower::whole_number(s.trim_matches(|c| c == '\'' || c == '"'))
}
