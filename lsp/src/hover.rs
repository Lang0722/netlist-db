//! What the editor shows over a name: the statement that defines it, and
//! for a pin of an `X` line the port that it connects.
use crate::{
    deck::{Deck, Place},
    evaluate::{ElementValue, How, PathValue, Scoped, engineering, shown},
};
use netlist_query::{ElementParams, Resolved};
use serde_json::Value;
use std::path::Path;

/// The most parameters of an element that a hover lists
const MAX_PARAMS: usize = 12;

/// The most caveats of a value that a hover gives
const MAX_CAVEATS: usize = 2;

/// The most characters of the text of a definition in a value line
const MAX_SOURCE: usize = 60;

/// The most lines of a statement that a hover shows
const MAX_LINES: usize = 12;

/// The statement of `text` that holds byte `offset`: its line and the `+`
/// lines after it, at most [`MAX_LINES`] of them, without the blank lines
/// and the comment lines between them. For a place on a `+` line, the
/// first line of the statement comes before it (which statement it is:
/// `.subckt inv a y` for a parameter on a later line), with a mark for
/// the lines between that are left out.
fn statement_at(text: &str, offset: usize) -> String {
    let start = text[..offset.min(text.len())]
        .rfind('\n')
        .map_or(0, |at| at + 1);
    let continues = |line: &str| line.trim_start().starts_with('+');
    // a line that does not end the statement, and is not of it
    let passed_over = |line: &str| {
        let line = line.trim_start();
        line.is_empty() || line.starts_with(['*', '$'])
    };
    let mut lines = text[start..].lines();
    let mut shown: Vec<&str> = lines.next().into_iter().collect();
    for line in lines {
        if passed_over(line) {
            continue;
        }
        if !continues(line) {
            break;
        }
        if shown.len() == MAX_LINES {
            shown.push("+ …");
            break;
        }
        shown.push(line);
    }
    if shown.first().is_some_and(|line| continues(line)) {
        let mut before = text[..start].lines().rev();
        let mut left_out = 0;
        let head = before.find(|line| {
            left_out += usize::from(continues(line));
            !continues(line) && !passed_over(line)
        });
        if let Some(head) = head {
            if left_out > 0 {
                shown.insert(0, "+ …");
            }
            shown.insert(0, head);
        }
    }
    shown.join("\n")
}

/// The Markdown text of the hover for `asked`, which `deck` defines at
/// `found` (of the answer of `netlist_query::language::definition`).
pub fn hover(deck: &Deck, asked: &Value, found: &Value) -> String {
    let number = |key: &str| found[key].as_u64().unwrap_or_default() as usize;
    let (file, start, end) = (number("file"), number("start"), number("end"));
    let text = &deck.files[file];
    let statement = statement_at(&text.text, start);
    let code = format!("```spice\n{statement}\n```");
    let place = format!(
        "{}:{}",
        text.path.file_name().unwrap_or_default().to_string_lossy(),
        deck.position(Place {
            file,
            offset: start
        })
        .line
            + 1
    );
    let what = match (asked["kind"].as_str(), found["kind"].as_str()) {
        (Some("include"), _) => return format!("included file `{}`", text.path.display()),
        (Some("pin"), _) => format!(
            "pin {} of `{}`: port `{}`",
            asked["pin"].as_u64().unwrap_or_default() + 1,
            asked["callee"].as_str().unwrap_or_default(),
            text.text.get(start..end).unwrap_or_default()
        ),
        (Some("argument"), _) => "argument of the function".to_owned(),
        (_, Some("subckt")) => "subckt".to_owned(),
        (_, Some("model")) => "model".to_owned(),
        (_, Some("param")) => "parameter".to_owned(),
        (_, Some("function")) => "parameter function".to_owned(),
        (_, Some("port")) => "port".to_owned(),
        _ => String::new(),
    };
    format!("{what} ({place})\n\n{code}")
}

/// The file name of `path`, as a hover names a file
fn file_name(path: &str) -> String {
    Path::new(path).file_name().map_or_else(
        || path.to_owned(),
        |name| name.to_string_lossy().into_owned(),
    )
}

/// A value for a reader: the number, the definition that gave it and its
/// line; or why there is no number. Then the caveats.
fn value_line(resolved: &Resolved) -> String {
    let mut line = match (resolved.value, &resolved.unresolved) {
        (Some(value), _) => shown(value),
        (None, Some(why)) => format!("no value: {why}"),
        (None, None) => "no value".to_owned(),
    };
    if let Some(step) = resolved.chain.first() {
        let text: String = step.text.chars().take(MAX_SOURCE).collect();
        let cut = if text.len() < step.text.len() {
            "…"
        } else {
            ""
        };
        line.push_str(&format!(" — `{text}{cut}`"));
        if let Some(loc) = &step.loc {
            line.push_str(&format!(" at {}:{}", file_name(&loc.file), loc.line));
        }
    }
    for caveat in resolved.caveats.iter().take(MAX_CAVEATS) {
        line.push_str(&format!("\n  - caveat: {caveat}"));
    }
    line
}

/// What a hover says before the values of `scoped`, when they are not
/// those of the deck of the document `document` as written
fn scope_note(scoped: &Scoped, document: &Path) -> String {
    let mut note = String::new();
    if let How::AsTopCell { subckt } = &scoped.how {
        note.push_str(&format!(
            "_No open deck instantiates `{subckt}`: these are its values as the top cell, with its defaults._\n\n"
        ));
    } else if scoped.root != document {
        note.push_str(&format!(
            "_Evaluated in the deck `{}`._\n\n",
            file_name(&scoped.root.to_string_lossy())
        ));
    }
    note
}

/// The last line of a list of instances, when the deck has more of them
fn more_note(scoped: &Scoped) -> &'static str {
    match scoped.how {
        How::Instances { more: true } => "\n- … and in more instances",
        _ => "",
    }
}

/// The Markdown text of the values of the parameter `name` in the scopes
/// of `scoped`, for a hover in the document `document`
pub fn param_text(
    name: &str,
    scoped: &Scoped,
    values: &[PathValue<Resolved>],
    document: &Path,
) -> String {
    let line = |value: &PathValue<Resolved>| match &value.result {
        Ok(resolved) => value_line(resolved),
        Err(why) => format!("no value: {why}"),
    };
    let body = match (&scoped.how, values) {
        (How::Instances { .. }, values) => {
            let lines: Vec<String> = values
                .iter()
                .map(|value| format!("- in `{}`: {}", value.path, line(value)))
                .collect();
            format!("**{name}**\n{}{}", lines.join("\n"), more_note(scoped))
        }
        (_, [value]) => format!("**{name}** = {}", line(value)),
        _ => String::new(),
    };
    format!("{}{body}", scope_note(scoped, document))
}

/// The Markdown text of the parameters of the element `name` in the
/// scopes of `scoped`, for a hover in the document `document`
pub fn element_text(
    name: &str,
    scoped: &Scoped,
    values: &[ElementValue],
    document: &Path,
) -> String {
    let params = |element: &ElementParams| {
        let mut lines: Vec<String> = element
            .params
            .iter()
            .take(MAX_PARAMS)
            .map(|p| format!("- `{}` = {}", p.name, value_line(p)))
            .collect();
        if element.params.len() > MAX_PARAMS {
            lines.push(format!("- … {} more", element.params.len() - MAX_PARAMS));
        }
        // what makes the whole answer less certain (an `m` on the path, …)
        for caveat in element.caveats.iter().take(MAX_CAVEATS) {
            lines.push(format!("- caveat: {caveat}"));
        }
        lines.join("\n")
    };
    let head = |element: &ElementParams| match &element.model {
        Some(model) => format!("{}, model `{model}`", element.kind),
        None => element.kind.clone(),
    };
    let several = matches!(scoped.how, How::Instances { .. });
    let mut body = String::new();
    for value in values {
        if !body.is_empty() {
            body.push_str("\n\n");
        }
        let place = if several {
            format!(" in `{}`", value.path)
        } else {
            String::new()
        };
        // (the values are those of one element, as written)
        let multiplier = value.multiplier.as_ref().map_or_else(String::new, |m| {
            format!(
                "\n- on this path `m` = {} ({}): HSPICE uses that many of this element in parallel",
                engineering(m.product),
                m.from.join(", ")
            )
        });
        match &value.result {
            Ok(element) => body.push_str(&format!(
                "**{name}**{place} — {}\n{}{multiplier}",
                head(element),
                params(element)
            )),
            Err(why) => body.push_str(&format!("**{name}**{place}: no values: {why}")),
        }
    }
    if several && matches!(scoped.how, How::Instances { more: true }) {
        body.push_str("\n\n… and in more instances");
    }
    format!("{}{body}", scope_note(scoped, document))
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

    #[test]
    fn a_plus_line_is_shown_after_the_first_line_of_its_statement() {
        let text = ".param a=1\n+ b=2\n* note\n\n+ c=3\n+ d=4\nr1 a b 1\n";
        assert_eq!(
            statement_at(text, text.find("b=2").unwrap()),
            ".param a=1\n+ b=2\n+ c=3\n+ d=4"
        );
        assert_eq!(
            statement_at(text, text.find("d=4").unwrap()),
            ".param a=1\n+ …\n+ d=4"
        );
        // (a `+` line that continues nothing)
        assert_eq!(statement_at("+ x=1\n", 2), "+ x=1");
    }
}
