# Probes: `$name` and `~` in the path of an include, and `;`

The parser reads the path of an `.include` or `.lib` line as written: a
`$name` in it is not replaced by the value of an environment variable, and
a `~` is not the home folder (`include_path` in `src/deck/paths.h`).
A file that is not found under the literal path is the Error
`file_unreadable`, and its statements are missing. Decks that name their
model library through a variable (`.lib '$PDK_DIR/models.lib' tt`) are
common, so the question has weight. More decks ask about `;`, which some
other simulators read as the start of a comment.

The decks here asked HSPICE P-2019.06-SP1-1 about these forms, one
question per deck. They ran on 2026-12-06, and each listing is next to
its deck (`hspice.lis`, with no `lic:` lines). HSPICE agrees with
netlist-db on every deck: it opens the literal path, and `;` does not
start a comment. `golden/NOTES.md` records the findings ("Includes and
libraries"; "Comments, quotes and continuation lines").

The decks are not golden cases: they have no `expected.json`.
`tests/golden.py` compares them with netlist-db. Each folder holds one `deck.sp`, in the style of
`golden/cases/*/deck.sp`. `pf_dollar_dir` and `pf_dollar_lib` also hold a
folder whose name is the seven characters `$pf_dir`, with the included
file in it: copy the folder whole. No deck needs a variable to be set.
`golden/tools/run_hspice.sh <folder>` runs one again.

## The decks

| Deck | Form | HSPICE | netlist-db reads |
|---|---|---|---|
| `pf_dollar_dir` | `.include '$pf_dir/pf_inc.inc'`, with no variable `pf_dir` and a folder named `$pf_dir` next to the deck | the literal path: rb=2k, no warning | the literal path: rb=2k, no diagnostic |
| `pf_dollar_lib` | the same for `.lib '$pf_dir/pf.lib' tt` | the literal path: rb=2k, no warning | the literal path: rb=2k, no diagnostic |
| `pf_env_unset` | `.include '$pf_unset_var/pf_inc.inc'`, with no such variable and no such folder | stops: `unable to open file "$pf_unset_var/pf_inc.inc"` | the Error `file_unreadable` for the literal path |
| `pf_installdir` | `.include '$installdir/pf_not_there.inc'` (HSPICE defines `installdir` itself) | stops: `unable to open file "$installdir/pf_not_there.inc"`: `$installdir` is not replaced | the Error `file_unreadable` for the literal path |
| `pf_tilde` | `.include '~/pf_not_there.inc'` | stops: `unable to open file "~/pf_not_there.inc"`: `~` is not the home folder | the Error `file_unreadable` for the literal path |
| `pf_semicolon` | `rb 1 0 b ; a note`, then a line that starts with `;` | stops at the `;` line: `unexpected symbol before or at ";"` | one Error `semicolon_comment` for the two lines, which are read without the `;` comment |
| `pf2_semicolon_tail` | `rb 1 0 b ; a note` alone | stops: `Undefined parameter or function definition "a" for rb`: the words after `;` are more values | the Error `semicolon_comment`; the `rb` line is read without the comment |
