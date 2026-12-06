# Probes: a `.lib` line with no words, a lone `.endl`, and a `+` line that starts with `=`

Five forms that a deck can hold by mistake, where the parser makes a
choice that no HSPICE run backs:

- A `.lib` line with no file and no section. With no `.endl` line after
  it, the parser gives a syntax error and reads on. With an `.endl` line
  after it, the parser takes it for the definition of a section and skips
  the lines up to the `.endl`, with no diagnostic
  (`src/parser/lib_line.rs`: every `.lib` line that is not the call of a
  section of a file is skipped to its `.endl`).
- An `.endl` line where no section is open: an unknown command.
- A `+` line that starts with `=`: the `=` joins the last word of the line
  before it. After `rb 1 0 b` it is text after the end of the statement;
  after `x1 1 0 s` it makes the parameter `s=5`, and the word before it,
  `0`, is the subckt name.

The decks here ask HSPICE P-2019.06 about these forms, one question per
deck. They have not run yet. They are not golden cases: they have no
`expected.json`, and the tests do not read them. Each folder holds one
`deck.sp`, in the style of `golden/cases/*/deck.sp`: a title line, the
lines under test between the parameters `b=2k` and `c=3k`, one resistor
per parameter with the parameter as its value, a source and `.op`.
`golden/tools/run_hspice.sh <folder>` runs one (`golden/NOTES.md`, "The
golden cases and how to regenerate them"); `scripts/hspice_kit/HANDOVER.md`
says what to do with the listing.

## The decks

| Deck | Form | netlist-db reads |
|---|---|---|
| `ol_lib_bare` | `.lib` alone, between two `.param` lines, no `.endl` in the deck | the Error `syntax_error` for the `.lib` line; rb=2k, rc=3k |
| `ol_lib_bare_endl` | `.lib` alone, then `.param c=3k`, then `.endl` | no diagnostic for the `.lib` line: the lines up to `.endl` are skipped, so `c` is not defined: the Error `undefined_param` for `rc`; rb=2k |
| `ol_endl_alone` | `.endl` alone, between two `.param` lines, no `.lib` in the deck | the Error `unknown_command` for the `.endl` line; rb=2k, rc=3k |
| `ol_plus_eq` | `rb 1 0 b`, then the line `+ =5` | the Error `trailing_text` for the `rb` line: the deck has no element `rb`; rc=3k |
| `ol_x_plus_eq` | `x1 1 0 s` (a subckt `s` is defined), then the line `+ =5` | the parameter `s=5` of `x1`, whose subckt name is then `0`: the Error `unresolved_subckt`; rc=3k |

## What a listing settles

- `ol_lib_bare` and `ol_lib_bare_endl` together say whether HSPICE reads a
  `.lib` line with no words as the start of a section. If `rc` is 3k in
  `ol_lib_bare_endl`, HSPICE does not skip the lines, and the parser must
  not either.
- If HSPICE stops on `ol_endl_alone`, the Error stays and its text should
  say that HSPICE rejects the deck; if it reads on with a warning, the
  level becomes Warning.
- For the two `+ =5` decks, the error text of the listing (or the value
  of `rb`, and the subckt that `x1` calls) says how HSPICE joins the line.
