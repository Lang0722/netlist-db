# Probes: a `.param` item with no value

The parser skips a `.param` item that has a name and no value, with the
warning "`.param a` has no value: the parameter is not defined. HSPICE
rejects the deck (a syntax error)", and reads the other items of the
statement: a name alone (`.param a`, `a` of `.param b=2k a c=3k`, `a` on
a `+` line), and a name and `=` with nothing after it, or with the next
item after it (`a` of `.param b=2k a= c=3k`: a word that a lone `=`
follows is the key of the next item). The reader is `read_param_item`
(`src/scan/items.h`).

The decks here asked HSPICE P-2019.06-SP1-1 about these forms, one
question per deck. They ran on 2026-12-06, and each listing is next to
its deck (`hspice.lis`, with no `lic:` lines). HSPICE stops on every form
with a syntax error. The owner chose to keep netlist-db's reading: a deck
with such an item still gives its other values, and the warning says that
HSPICE rejects the deck. `golden/NOTES.md`, "Differences that stay:
HSPICE stops and netlist-db reads a value", records the difference.

The decks are not golden cases: they have no `expected.json`.
`tests/golden.py` has them as known differences. Each folder holds one `deck.sp`, in the style of
`golden/cases/*/deck.sp`: a title line, the `.param` lines under test with
the parameters `b=2k` and `c=3k` next to the item with no value, one
resistor per such parameter with the parameter as its value, a source and
`.op`. `golden/tools/run_hspice.sh <folder>` runs one again.

## The decks

| Deck | Form | HSPICE | netlist-db reads |
|---|---|---|---|
| `pn_alone` | `.param a` alone, between two `.param` lines | stops: `syntax error at or before "a"` | the warning for `a`; rb=2k, rc=3k |
| `pn_eq_end` | `.param a=` alone | stops: `syntax error at or before ".param" "c" "=" "3k"` (the tokens of the next line) | the warning for `a`; rb=2k, rc=3k |
| `pn_between` | `.param b=2k a c=3k` | stops: `syntax error at or before "a" "c" "=" "3k"` | the warning for `a`; rb=2k, rc=3k |
| `pn_plus_line` | `.param b=2k` / `+ a c=3k` | stops: `syntax error at or before "a" "c" "=" "3k"` | the warning for `a`; rb=2k, rc=3k |
| `pn_eq_next` | `.param b=2k a= c=3k` | stops: `Illegal character in statement in column 2 : c=3k` | the warning for `a`; rb=2k, rc=3k (`c` is a key) |
| `pn_used` | `.param a` and `ra 1 0 'a+1k'` | stops at the `.param` line: `syntax error at or before "a"` | the warning for `a`; `ra` has no value, and the Error `undefined_param` says that HSPICE rejects the deck; rb=2k |
| `pn_plus_mid` | `.param x = b + c` | stops: `extra '+' found is ignored` (a warning), then `syntax error at or before "c"` | the Error "text after the end of the statement": `x` is not defined and `rx` has no value; rb=2k, rc=3k (both stop: they agree) |

One deck of an old round has this form: `ab_short_pa` of round f4
(`scripts/hspice_kit/rounds/forms4.py`), `.pa x`, which asked whether
`.pa` is a short form of `.param`. Its listing was not stored, and
`golden/NOTES.md` does not name it. netlist-db read it as the Error "text
after the end of the statement"; it now gives the warning for `x`.
