# Probes: a `.param` item with no value

The parser skips a `.param` item that has a name and no value, with the
warning "`.param a` has no value: the parameter is not defined", and reads
the other items of the statement: a name alone (`.param a`, `a` of
`.param b=2k a c=3k`, `a` on a `+` line), and a name and `=` with nothing
after it, or with the next item after it (`a` of `.param b=2k a= c=3k`: a
word that a lone `=` follows is the key of the next item). The rule is in
the module doc of `src/parser/tokens/assignments.rs`. HSPICE was not asked
about these forms. `golden/NOTES.md`, "Choices not probed", states the
choice; the decks here ask HSPICE P-2019.06 about it, one question per
deck.

They are not golden cases: they have no `hspice.lis` and no
`expected.json`, and the tests do not read them. Once a deck has run, its
folder can move to `golden/cases/` with its listing and its expected
answers (`golden/NOTES.md`, "The golden cases and how to regenerate them"),
and the NOTES bullet of the choice moves to the findings.

## How to run them

Each folder holds one `deck.sp`, in the style of `golden/cases/*/deck.sp`:
a title line, the `.param` lines under test with the parameters `b=2k` and
`c=3k` next to the item with no value, one resistor per such parameter
with the parameter as its value, a source and `.op`. The resistor values
of the listing tell which parameters exist; a deck that HSPICE rejects
tells it by its error. On the machine that reaches the VM:

```
golden/tools/run_hspice.sh scripts/hspice_kit/param_no_value/pn_alone
```

writes `hspice.lis` into the folder (one folder per run). Compare the
`.op` resistor values, and the warnings and errors of the listing, with
the column "netlist-db reads" below, which is what `resolve_element` gives
for each resistor.

## The decks

| Deck | Question | netlist-db reads |
|---|---|---|
| `pn_alone` | A line with a name alone (`.param a`) between two `.param` lines: does HSPICE stop, warn, or pass over it? | the warning for `a`; rb=2k, rc=3k |
| `pn_eq_end` | A line with a name and `=` and nothing after it (`.param a=`) | the warning for `a`; rb=2k, rc=3k |
| `pn_between` | A name alone between two items of one line (`.param b=2k a c=3k`): are `b` and `c` defined? | the warning for `a`; rb=2k, rc=3k |
| `pn_plus_line` | A name alone on the `+` line of a statement, before an item (`.param b=2k` / `+ a c=3k`) | the warning for `a`; rb=2k, rc=3k |
| `pn_eq_next` | A name and `=` before the next item (`.param b=2k a= c=3k`): is `c` a key, or the value of `a` (then `=3k` is left over)? | the warning for `a`; rb=2k, rc=3k (`c` is a key) |
| `pn_used` | A resistor that reads a name with no value (`.param a`, `ra 1 0 'a+1k'`): is `a` defined (as 0: ra=1k), or does HSPICE stop on it? | the warning for `a`; `ra` has no value, and the Error `undefined_param` says that HSPICE rejects the deck; rb=2k |
| `pn_plus_mid` | A `+` in the middle of a line, before a name (`.param x = b + c`): is it arithmetic without quotes (rx=5k), `x=b` and then a name with no value (rx=2k), or does HSPICE stop? | the Error "text after the end of the statement": `x` is not defined and `rx` has no value; rb=2k, rc=3k. A `+` in a line does not start a continuation line, so `c` is not an item with no value |

One deck of an old round has this form: `ab_short_pa` of round f4
(`scripts/hspice_kit/rounds/forms4.py`), `.pa x`, which asked whether
`.pa` is a short form of `.param`. Its listing was not stored, and
`golden/NOTES.md` does not name it. netlist-db read it as the Error "text
after the end of the statement"; it now gives the warning for `x`.
