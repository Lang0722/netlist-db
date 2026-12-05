//! What the editor shows over a name: the statement that defines it, and
//! for a pin of an `X` line the port that it connects.
use crate::{
    deck::Deck,
    index::DefKind,
    resolve::{Asked, Found},
};

/// The most lines of a statement that a hover shows
const MAX_LINES: usize = 12;

/// The statement of `text` that holds byte `offset`: its line and the `+`
/// lines after it, at most [`MAX_LINES`] of them.
fn statement_at(text: &str, offset: usize) -> String {
    let start = text[..offset.min(text.len())]
        .rfind('\n')
        .map_or(0, |at| at + 1);
    let mut lines = text[start..].lines();
    let mut shown: Vec<&str> = lines.next().into_iter().collect();
    for line in lines {
        if !line.trim_start().starts_with('+') {
            break;
        }
        if shown.len() == MAX_LINES {
            shown.push("+ …");
            break;
        }
        shown.push(line);
    }
    shown.join("\n")
}

/// The Markdown text of the hover for `asked`, which `deck` defines at
/// `found`.
pub fn hover(deck: &Deck, asked: &Asked, found: &Found) -> String {
    let file = &deck.files[found.file];
    let statement = statement_at(&file.text, found.span.start);
    let code = format!("```spice\n{statement}\n```");
    let place = format!(
        "{}:{}",
        file.path.file_name().unwrap_or_default().to_string_lossy(),
        deck.position(crate::deck::Place {
            file: found.file,
            offset: found.span.start
        })
        .line
            + 1
    );
    let what = match (asked, found.def.map(|def| deck.index.defs[def].kind)) {
        (Asked::Include(_), _) => return format!("included file `{}`", file.path.display()),
        (Asked::Pin { callee, at, .. }, _) => format!(
            "pin {} of `{callee}`: port `{}`",
            at + 1,
            deck.text(found.file, &found.span)
        ),
        (_, Some(DefKind::Subckt)) => "subckt".to_owned(),
        (_, Some(DefKind::Model)) => "model".to_owned(),
        (_, Some(DefKind::Param)) => "parameter".to_owned(),
        (_, Some(DefKind::Func)) => "parameter function".to_owned(),
        (_, Some(DefKind::Port)) => "port".to_owned(),
        (_, None) => String::new(),
    };
    format!("{what} ({place})\n\n{code}")
}

#[cfg(test)]
mod tests {
    use super::statement_at;

    #[test]
    fn a_statement_is_shown_with_its_plus_lines() {
        let text = "r1 a b 1\n.subckt inv a y\n+ vdd vss\n  + w=1\nm1 y a 0 0 n\n";
        let at = text.find("inv").unwrap();
        assert_eq!(
            statement_at(text, at),
            ".subckt inv a y\n+ vdd vss\n  + w=1"
        );
        assert_eq!(statement_at(text, 0), "r1 a b 1");
    }
}
