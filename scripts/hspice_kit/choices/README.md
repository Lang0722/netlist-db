# Probes: the choices that HSPICE had not confirmed

`golden/NOTES.md` had a list of readings that netlist-db chose without an answer of
HSPICE ("Choices not probed"). The decks here asked HSPICE P-2019.06 about them on
2026-12-23, one question for each deck. The first line of a deck is its question,
and `hspice.lis` is the answer. The findings of `golden/NOTES.md` give the rules that
the answers show, with the deck of each, by the subject:

| Decks | Subject |
|---|---|
| `name_*`, `*_from_outside`, `path_*` | names: a `\`, characters, and a node or an element by its path |
| `r_*`, `c_*`, `l_*`, `m_zero_*`, `cond_*` | the values of element lines |
| `r_caret`, `r_digits_*`, `param_digits_*`, `param_quoted_*`, `*_digits` | a word that starts with a number |
| `k_*`, `f_*`, `h_*`, `e_path` | the inductors, the sources and the nodes that a line names |
| `card_*`, `two_cards`, `mdl_level_*` | `.model` cards |
| `scale_*` | the sizes that `.option scale` multiplies |
| `ring_*`, `override_*`, `param_*`, `stat_*`, `key_next_line` | parameters |
| `prot_*`, `unprot_words` | plain `.prot` regions: what is in them counts; text after `.prot` and `.unprot` |
| `reserved_*` | the names `temper`, `time` and `hertz` for a parameter, and the names that are free |
| `if_*` | a condition that reads `temper`, and one that reads a value of an X line |
| `ends_*`, `element_*`, `control_*`, `lib_*`, `include_cycle`, `subckt_unused` | the lines and blocks of a deck |
| `unknown_command_*`, `quote_open_*`, `kept_fft_braces`, `title_braces`, `func_command_braces` | a quote with no end, and `{}`, in a command |

`k_path_unknown`, `k_path_unknown_mixed` and `k_path_element_dot_owner` have no
listing: HSPICE ends with an empty one, each time.

`tests/golden.py` compares each other deck with netlist-db: whether the deck stops,
its nodes, its devices and the values of its resistors. The decks have no
`expected.json`. `golden/tools/run_hspice.sh <folder>` runs one again.
