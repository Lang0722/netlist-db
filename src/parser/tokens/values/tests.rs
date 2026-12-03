//! Tests of the value after `=`: where a conditional value without quotes
//! ends, and what is read when it cannot be read whole.
use super::{assigned_value, conditional_value, group_value};
use crate::{ast::ValueBuilder, span::span};

/// What [`group_value`] reads from `s`: the text of the value (a number as
/// `#` and its value), and the rest of `s`. `None` when it reads nothing.
fn read(s: &str) -> Option<(String, &str)> {
    let (rest, v) = group_value(span(s, 0)).ok()?;
    let value = match v {
        ValueBuilder::Num(x) => format!("#{x}"),
        ValueBuilder::Expr(sp) => s[sp.start..sp.end()].to_owned(),
    };
    Some((value, rest.fragment()))
}

#[test]
fn conditionals_without_spaces() {
    for (s, value, rest) in [
        ("a>b?1:2", "a>b?1:2", ""),
        ("a>b?1:2 b=2", "a>b?1:2", " b=2"),
        ("(a>b)?100:200", "(a>b)?100:200", ""),
        ("a<b?3:4 v=5", "a<b?3:4", " v=5"),
        ("a>b?1:c>d?2:3", "a>b?1:c>d?2:3", ""),
        ("a?b?c:d:e", "a?b?c:d:e", ""),
        ("a>b?max(a,b):0", "a>b?max(a,b):0", ""),
        ("a>b?max(a, b):0 c=1", "a>b?max(a, b):0", " c=1"),
        ("a<=b&&c!=d?7k:8k", "a<=b&&c!=d?7k:8k", ""),
        ("a>=b||c==d?1:2", "a>=b||c==d?1:2", ""),
        ("1>2?3:4", "1>2?3:4", ""),
        ("a>-1?-2:+3", "a>-1?-2:+3", ""),
        ("a>b?c*2:d", "a>b?c*2:d", ""),
        ("x>y?1u:2u)", "x>y?1u:2u", ")"),
        ("a>b?1:2,c=3", "a>b?1:2", ",c=3"),
        // comparisons and logical operators alone
        ("a>b", "a>b", ""),
        ("a==b c=1", "a==b", " c=1"),
        ("a&&b", "a&&b", ""),
        ("a||b", "a||b", ""),
        ("2<3", "2<3", ""),
        // `!`
        ("!a?1:2", "!a?1:2", ""),
        ("!a", "!a", ""),
        ("!!a", "!!a", ""),
        ("!(a>b)", "!(a>b)", ""),
        ("a&&!b", "a&&!b", ""),
        // `$`: in a name, and a comment after a number (decks `cm_dollar_*`)
        ("a$b>1?1:2", "a$b>1?1:2", ""),
        ("a<b?2:3$c", "a<b?2:3", "$c"),
        ("a<b?x$y:3", "a<b?x$y:3", ""),
        // a `:` with no open `?`
        ("a>b?1:2:3", "a>b?1:2", ":3"),
        // a ternary inside parentheses was read before, and still is
        ("(a>b?1:2)*3", "(a>b?1:2)*3", ""),
    ] {
        assert_eq!(read(s), Some((value.to_owned(), rest)), "{s:?}");
    }
}

#[test]
fn conditionals_with_spaces() {
    for (s, value, rest) in [
        ("a > b ? 10 : 20", "a > b ? 10 : 20", ""),
        ("a > b ? 10 : 20 c=1", "a > b ? 10 : 20", " c=1"),
        ("a>b ? 1:2", "a>b ? 1:2", ""),
        ("a>b? 1 :2", "a>b? 1 :2", ""),
        ("a\t>\tb\t?\t1\t:\t2", "a\t>\tb\t?\t1\t:\t2", ""),
        ("a == b ? 1 : 2 $ c", "a == b ? 1 : 2", " $ c"),
        ("a <= b && c != d ? 1 : 2", "a <= b && c != d ? 1 : 2", ""),
        ("a > b ? 1 : c > d ? 2 : 3", "a > b ? 1 : c > d ? 2 : 3", ""),
        ("(a > b) ? 1 : 2", "(a > b) ? 1 : 2", ""),
        ("a > b ? (c * 2) : d", "a > b ? (c * 2) : d", ""),
        ("a && ! b ? 1 : 2", "a && ! b ? 1 : 2", ""),
        ("a > b ? max(a, b) : 0", "a > b ? max(a, b) : 0", ""),
        // a part ends at a space: ` * 2` is what follows the value
        ("a < b ? c : d * 2", "a < b ? c : d", " * 2"),
        ("a > b ? 1 : 2 \r\n", "a > b ? 1 : 2", " \r\n"),
    ] {
        assert_eq!(read(s), Some((value.to_owned(), rest)), "{s:?}");
    }
}

/// A text that is not a conditional as a whole: its longest beginning
/// without spaces that is one, else the value read before conditionals.
/// The text after it is what the statement cannot place, as before.
#[test]
fn texts_that_are_not_read_whole() {
    for (s, value, rest) in [
        // spaces, but no `?`: the text after the space can be read today
        // (`.param x = a >= b` defines `>`)
        ("a > b", "a", " > b"),
        ("a >= b", "a", " >= b"),
        ("a>b && c", "a>b", " && c"),
        ("!a && b", "!a", " && b"),
        // arithmetic with spaces in a part
        ("a > b ? c * 2 : d", "a", " > b ? c * 2 : d"),
        ("a>b?c * 2:d", "a>b", "?c * 2:d"),
        // a `?` with no `:`, an operator with no part after it
        ("a>b?1", "a>b", "?1"),
        ("a>b ?", "a>b", " ?"),
        ("a>b?1:", "a>b", "?1:"),
        ("a>-", "a", ">-"),
        ("a> *b", "a", "> *b"),
        // a quoted part
        ("a>b?'x':y", "a>b", "?'x':y"),
        ("'a'>b?1:2", "a", ">b?1:2"),
        ("agauss(0,0,'2')>1?1:2", "agauss(0,0,'2')", ">1?1:2"),
        // the next `+` line
        ("a > b ?\n+ 10 : 20", "a", " > b ?\n+ 10 : 20"),
        ("a>b?\n+1:2", "a>b", "?\n+1:2"),
        // not operators
        ("a=b", "a", "=b"),
        ("a&b", "a", "&b"),
        ("a|b", "a", "|b"),
        ("a!b", "a", "!b"),
    ] {
        assert_eq!(read(s), Some((value.to_owned(), rest)), "{s:?}");
    }
    assert_eq!(read("!=a"), None);
    assert_eq!(read("! a"), None);
    assert_eq!(read("*a"), None);
}

/// Where a value ends at the edges of the grammar: an operator that is not
/// one, a part that is not one, spaces after a whole conditional, and the
/// characters that the plain reader leaves.
#[test]
fn edges_of_the_grammar() {
    for (s, value, rest) in [
        // a `:` with no `?` before it, and a `?` that is still open
        ("a>b:c", "a>b", ":c"),
        ("a?b?c:d", "a", "?b?c:d"),
        // a whole conditional without spaces, then operators with spaces:
        // the value goes on while it stays whole
        ("a>b?1:2 ? 3 : 4", "a>b?1:2 ? 3 : 4", ""),
        ("a>b?1:2 > c d", "a>b?1:2 > c", " d"),
        ("a>b?1:2>", "a>b?1:2", ">"),
        // `!`: with spaces, many, and before `=`
        ("! !a?1:2", "! !a?1:2", ""),
        ("a&&!=b", "a", "&&!=b"),
        // the text after an operator is not a part
        ("a>*b", "a", ">*b"),
        ("a>(b", "a", ">(b"),
        ("a>$b", "a", ">$b"),
        ("a=>b", "a", "=>b"),
        ("a<>b", "a", "<>b"),
        ("a<<b", "a", "<<b"),
        ("a&&&b", "a", "&&&b"),
        // `$` in a name inside a part
        ("a>b$c?1:2", "a>b$c?1:2", ""),
        // CR is a space; a space that is not ASCII is not
        ("a\r>\rb\r?\r1\r:\r2", "a\r>\rb\r?\r1\r:\r2", ""),
        ("a\u{a0}>b?1:2", "a", "\u{a0}>b?1:2"),
        // a first part in double quotes, or that goes on on a `+` line
        ("\"a\">b?1:2", "a", ">b?1:2"),
        ("max(1,\n+ 2)>1?1:2", "max(1,\n+ 2)", ">1?1:2"),
    ] {
        assert_eq!(read(s), Some((value.to_owned(), rest)), "{s:?}");
    }
    assert_eq!(read("!!=a"), None);
    // a first part in parentheses (an `M` line), with spaces around the
    // operators
    let end = |s: &str| {
        conditional_value(span(s, 0))
            .ok()
            .map(|(rest, _)| s.len() - rest.fragment().len())
    };
    assert_eq!(end("(a>b) ? 1u : 2u w=1u"), Some(15));
    assert_eq!(end("(a>b)>c w=1u"), Some(7));
    assert_eq!(end("(a>b) > c w=1u"), None);
}

/// The values without the new characters are read as before: numbers stay
/// numbers, and a list of numbers is one value.
#[test]
fn plain_values_do_not_change() {
    for (s, value, rest) in [
        ("1k", "#1000", ""),
        ("1k b=2", "#1000", " b=2"),
        ("a*2", "a*2", ""),
        ("a * 2", "a", " * 2"),
        ("max(1k, 3k)", "max(1k, 3k)", ""),
        ("1u$ w=9u", "#0.000001", "$ w=9u"),
        ("a:b", "a:b", ""),
    ] {
        assert_eq!(read(s), Some((value.to_owned(), rest)), "{s:?}");
    }
    let (rest, v) = assigned_value(span("0,0 r=1", 0)).unwrap();
    assert!(matches!(v, ValueBuilder::Expr(sp) if sp.start == 0 && sp.end() == 3));
    assert_eq!(*rest.fragment(), " r=1");
}

/// [`conditional_value`] reads only a value with an operator outside its
/// parentheses (the value of an `M` line that starts with `(`).
#[test]
fn conditional_value_needs_an_operator() {
    let end = |s: &str| {
        conditional_value(span(s, 0))
            .ok()
            .map(|(rest, _)| s.len() - rest.fragment().len())
    };
    assert_eq!(end("(a>b)?1u:2u w=1u"), Some(11));
    assert_eq!(end("(a>b) w=1u"), None);
    assert_eq!(end("(2u + 3u)"), None);
    assert_eq!(end("!a w=1"), Some(2));
}
