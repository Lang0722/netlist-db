#!/usr/bin/env python3
"""Checks the elaboration against HSPICE: every deck that HSPICE P-2019.06 ran.

These are the cases of golden/cases and the decks of the probe kits
(scripts/hspice_kit), each a folder with the deck and the listing of HSPICE. What
HSPICE printed is the value of each resistor by its path, and how many nodes,
subckt instances and devices of each type the circuit has. `expected.json` holds
the values for a case, and golden/tools/lis2json.py reads them from the listing of
a kit deck. This script runs `spice_elab --list` on each deck and compares these
with the circuit. For a deck that HSPICE rejects, the netlist or the circuit must
have an error, and for one that it runs, neither may have one. The voltage of an
`.ic` must be that of its node in the operating point, where HSPICE holds it, and the
temperatures must be those of the operating point. The tables that `.print` gives for a
`.dc`, an `.ac` and a `.tran` must have the points of the analyses.

    python3 tests/golden.py            # every deck
    python3 tests/golden.py NAME...    # these decks, with their differences in full

HSPICE prints the resistance of an element as it simulates it: the value of the
line, times its `scale`, at the temperature of the element, divided by its
multiplier. The circuit keeps these apart, so they are put together here.

Not compared: a resistor that `extra.skip_value_check` names or that HSPICE computes
from its model card, and the decks of KNOWN_BY_REASON below.
"""
import json
import os
import re
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from repo import ROOT, tool

sys.path.insert(0, os.path.join(ROOT, "golden", "tools"))
import lis2json  # noqa: E402

CASES = os.path.join(ROOT, "golden", "cases")
KITS = os.path.join(ROOT, "scripts", "hspice_kit")
TOOL = tool("spice_elab")

# The types of devices, as `spice_elab --list` and the statistics of a listing name them
KINDS = {
    "R": "resistors", "C": "capacitors", "L": "inductors", "K": "mutual_inds", "V": "volt_srcs",
    "I": "curr_srcs", "E": "vcvs", "F": "cccs", "G": "vccs", "H": "ccvs", "D": "diodes",
    "Q": "bjts", "J": "jfets", "M": "mosfets",
}

# The decks where netlist-db is known to differ from HSPICE, by the reason. A deck that no
# longer differs fails the check until it is off this list.
KNOWN_BY_REASON = {
    # ---- HSPICE and netlist-db count or name another way
    "two instances have the same full name (an X line named `xa.xb`): HSPICE gives the name to "
    "the one it creates first, and the circuit holds both": """
        hier_dotted_collision_order hier_dotted_collision_order_rev hier_dotted_collision_shift
        hier_dotted_collision_xline_order""",
    "the subckt is defined in a `.prot` region, which the parser reads by default; the listing "
    "does not count what is in it": "prot_subckt",
    "HSPICE merges two instances between the same nodes: its values are those of both":
        "nr_port_gnd_nested_pass",
    "two nodes of two instances have the same full name, and are one node in HSPICE "
    "(docs/KNOWN_ISSUES.md)": "node_dotted_two_splits_a node_dotted_two_splits_b",
    "HSPICE makes nodes in a MOSFET for its drain and source resistance": "mos_positional_all",
    "HSPICE reads the word before the model name of a C line as a node":
        "cap_name_model cap_value_model",
    "HSPICE leaves a time out of its table for the second point of the sweep": "tran_data_sweep",
    # ---- choices
    "`dec` from a value below 0 gives points in HSPICE that are no decades: an error here":
        "dc_dec_cross dc_dec_negative",
    "in HSPICE a `\\` joins the blank after it to the name; the tools that write `\\name\\ ` mean "
    "the end of the name": "name_backslash_end",
    "a `.param` item with no value is a warning, so that the deck keeps its other values (a "
    "choice of the owner)": "cdl_header pn_alone pn_between pn_eq_end pn_eq_next pn_plus_line",
    "HSPICE reads the name of an undefined function as an output variable (golden/NOTES.md, "
    "Known differences)": "func_nested_global",
    # ---- to correct
    "`.ic v(a,b)=1` does not read; HSPICE gives a warning and holds `a` at 0": "ic_two_nodes",
    "the `.data` blocks of all levels have one list of names in HSPICE, without those of a "
    "subckt that no line calls (docs/KNOWN_ISSUES.md)": """
        data_body_param data_if_twice data_in_unused_body data_twice_bodies data_twice_body
        data_twice_body_first""",
    "a card name with `&` or `!`: these are operators of a condition too, and the parser rejects a "
    "condition with no quotes before the cards are known": "r_model_amp r_model_bang",
    "an F or an H line in a body can name a V source of a caller, and a K line an inductor by "
    "its path from the top level (docs/KNOWN_ISSUES.md)": """
        f_source_caller_and_top f_source_of_caller f_source_two_callers f_top_source_in_body
        h_top_source_in_body k_path_from_top""",
    "in quotes, `#` and `:` after a number are errors here": "param_quoted_colon param_quoted_hash",
    "a parenthesis after a number on an R line is an error here": "r_number_paren r_number_paren_tc",
    "`dmod 2.5.1` on a D line is read as `sub 1n4148` is, the name of a model that starts with a "
    "digit": "d_area_points",
    "nothing checks a P line": "probe_noxref",
    "a line with one word is a warning in HSPICE, also in a `.control` block, which HSPICE "
    "does not know": """
        control_comments control_display control_elements control_empty control_end control_exit
        control_op control_quit control_reset control_run element_alone element_alone_m
        element_alone_x""",
    "of two sections with one name, HSPICE reads the first": "lib_two_sections",
    "HSPICE rejects `- - -` in an expression": "minus_minus",
    "the values of an X line that lead back to one another":
        "override_ring ring_chain ring_three_reader",
    "a statistical function must be the whole value of a `.param`, with no quotes": """
        override_stat stat_quoted stat_quoted_sum stat_sum stat_times""",
    "a `'` with no end in a command that HSPICE does not know": "unknown_command_quote",
    "a second `R` after a PWL": "pwl_repeat_two",
}
KNOWN = {deck for decks in KNOWN_BY_REASON.values() for deck in decks.split()}


def folders():
    """The folder of each deck by its name."""
    found = {name: os.path.join(CASES, name) for name in os.listdir(CASES)}
    for kit in os.listdir(KITS):
        for folder, _, files in os.walk(os.path.join(KITS, kit)):
            if "hspice.lis" in files and "deck.sp" in files:
                found[os.path.basename(folder)] = folder
    return found


def expected_of(folder):
    """What HSPICE printed for the deck in `folder`, in the form of an expected.json."""
    path = Path(folder)
    if (path / "expected.json").exists():
        return json.loads((path / "expected.json").read_text(encoding="utf-8"))
    return lis2json.convert(
        (path / "hspice.lis").read_text(encoding="utf-8", errors="replace"), path.name,
        lis2json.deck_elements(path), lis2json.deck_alter_count(path),
        lis2json.deck_x_lines(path))


def listing_of(folder):
    with open(os.path.join(folder, "hspice.lis"), encoding="utf-8", errors="replace") as listing:
        return listing.read()


def temperatures(listing):
    """The temperature of the first operating point, and the one of `.option tnom`; None for
    a listing with no operating point."""
    found = re.search(r"operating point information tnom= *(\S+) temp= *(\S+)", listing)
    return (float(found.group(2)), float(found.group(1))) if found else None


def resistance(fields, temperature, nominal):
    """What HSPICE prints for the row `fields` of a resistor: the `m` resistors in
    parallel, times the `scale` of the line, at the temperature of the element."""
    params = {}
    for param in fields[6].lower().split():
        name, _, value = param.partition("=")
        if not value.startswith("{"):
            params[name] = float(value)
    rise = temperature + params.get("dtemp", 0.0) - nominal
    drift = 1 + params.get("tc1", 0.0) * rise + params.get("tc2", 0.0) * rise * rise
    return float(fields[4]) * params.get("scale", 1.0) * drift / float(fields[5][2:])


def statistics(listing):
    """The counts of the `Circuit Statistics` of a listing by their names; without those that
    HSPICE changes itself."""
    block = re.search(r"Circuit Statistics(.*?)\n *\n", listing, re.S)
    counts = {}
    for name, count in re.findall(r"# (\w+) *= *(\d+)", block.group(1) if block else ""):
        if name == "nodes" or name in KINDS.values():
            counts[name] = int(count)
    if "terminated to 1 meg resistor" in listing:  # (a resistor that HSPICE adds)
        counts.pop("resistors", None)
    if counts.get("nodes") == 0:  # (no analysis: HSPICE made no nodes)
        del counts["nodes"]
    return counts


def full_name(directory, number, name):
    """The name of the listing `1:n` with the path of the circuit: `x1.n`."""
    path = directory[int(number)][0] if int(number) != 0 else ""
    return f"{path}.{name}" if path else name


def node_voltages(listing):
    """The voltages of the first operating point by the full names of the nodes."""
    directory = lis2json.parse_directory(listing.splitlines())
    table = re.search(r"node +=voltage.*?\n(.*?)\n *\*\*\*\*", listing, re.S)
    rows = re.findall(r"(\d+):(\S+) *= *(\S+)", table.group(1) if table else "")
    return {
        full_name(directory, number, name): lis2json.parse_value(value)
        for number, name, value in rows
    }


def couplings(listing):
    """{K line: its two inductors}, by their full names, from the table of `.option list`."""
    directory = lis2json.parse_directory(listing.splitlines())
    table = re.search(r"coupled +inductors.*?\n(.*?)\n *\*\*\*\*", listing, re.S)
    rows = re.findall(r"^ +(\S+) +(\S+) +(\S+) +\S+ +\S+ *$", table.group(1) if table else "", re.M)
    names = ([full_name(directory, *word.split(":", 1)) for word in row] for row in rows)
    return {name: " ".join(pair) for name, *pair in names}


TABLES = {"dc transfer curves": "dc", "ac analysis": "ac", "transient analysis": "tran"}


def printed_points(listing):
    """What the tables of the first run have in their first column, in the order of the listing:
    {dc, ac or tran: [(the point of the outer loop, the points of the inner one)]}"""
    tables = {}
    kind = outer = None
    lines = iter(listing.split("job statistics summary")[0].splitlines())
    for line in lines:
        heading = re.search(r"\*{6} (.*?) +tnom=", line)
        if heading:
            kind = TABLES.get(heading.group(1))
        point = re.match(r" *\*{3} .*= *(\S+) *\*{3} *$", line)
        if point:
            outer = lis2json.parse_value(point.group(1))
        if line != "x":
            continue
        rows = [row.split() for row in iter(lambda: next(lines), "y")]
        points = [lis2json.parse_value(row[0]) for row in rows[3:] if row]
        tables.setdefault(kind, []).append((outer, points))
    return tables


def times_of(row):
    """The times of a row `analysis tran 1e-9..1e-8 start=2e-9`"""
    times = [0.0]
    start = stop = 0.0
    for word in row[2:]:
        if word.startswith("start="):
            start = float(word[len("start="):])
        elif ".." in word:
            step, stop = map(float, word.split(".."))
            while times[-1] < stop * (1 - 1e-9):
                times.append(times[-1] + step)
    times[-1] = min(times[-1], stop)
    return [time for time in times if time >= start * (1 - 1e-9)]


def planned_points(rows):
    """What `printed_points` must be, by the analyses in the output of `spice_elab --list`"""
    temperatures = next(row[1:] for row in rows if row[0] == "temperature")
    planned = {}
    for k, row in enumerate(rows):
        if row[0] != "analysis" or row[1] not in TABLES.values():
            continue
        loops = [times_of(row)] if row[1] == "tran" and len(row) > 2 else []
        for loop in rows[k + 1:]:
            if loop[0] != "loop":
                break
            points = [float(point.split(",")[0]) for point in loop[4].split()]
            if loop[2] == "time" and points[0] > 0:
                points.insert(0, 0.0)
            if loops and loop[1] == "data":  # (the listing has the number of the row)
                points = list(range(1, len(points) + 1))
            loops.append(points)
        inner, outer = (loops + [[None]])[:2]
        planned.setdefault(row[1], []).append([(point, inner) for _ in temperatures
                                               for point in outer])
    return planned


def same_points(kind, printed, planned):
    """Whether the tables `printed` for `kind` are those of `planned`, one or more for each"""
    def is_near(a, b):
        return a == b or abs(a - b) <= 1e-4 * abs(b)

    def is_table(a, b):
        points = b[1]
        if kind == "tran" and (a[1][-1:] == [0.0] or len(a[1]) < len(points)):
            # HSPICE can print 0 for the last time, or nothing (`tran_five_past`, `tran_uneven_end`)
            points = points[:-1] + a[1][len(points) - 1:]
        return (a[0] is None or b[0] is None or is_near(a[0], b[0])) and len(a[1]) == len(
            points) and all(map(is_near, a[1], points))

    copies, rest = divmod(len(printed), len(planned))
    return rest == 0 and all(
        is_table(table, planned[k // copies]) for k, table in enumerate(printed))


def plain(name):
    """A name as the listing has it: `spice_elab` prints it as the deck writes it."""
    return re.sub(r"\\([^A-Za-z0-9\s])", r"\1", name).lower()


def circuit(rows, counts):
    """The circuit in the `rows` of `spice_elab --list`: {resistor path: value / m, or None for
    one that only its model card gives}, the totals, {node: voltage} of the `.ic` lines,
    {K line: its two inductors}, and the two temperatures. `counts`: what it has on stderr."""
    temperature, nominal = (next(float(row[1]) for row in rows if row[0] == name)
                            for name in ("temperature", "nominal temperature"))
    resistors = {}
    held = {}
    coupled = {}
    totals = dict.fromkeys(KINDS.values(), 0)
    for fields in rows:
        if fields[0] == "ic":
            held[plain(fields[1])] = float(fields[2])
        if len(fields) < 6 or fields[0] not in KINDS:
            continue
        totals[KINDS[fields[0]]] += 1
        if fields[0] == "R":
            has_value = fields[4] != "-"
            resistors[plain(fields[1])] = (
                resistance(fields, temperature, nominal) if has_value else None)
        if fields[0] == "K":
            coupled[plain(fields[1])] = plain(fields[4]).partition(" k=")[0]
    # (the last line on stderr has the counts; the top level is an instance too)
    counts = re.search(rb"(\d+) node\(s\), (\d+) instance\(s\)", counts)
    totals["nodes"] = int(counts.group(1))
    totals["subckt_instances"] = int(counts.group(2)) - 1
    return resistors, totals, held, coupled, (temperature, nominal)


def differences(folder):
    """The differences between HSPICE and the circuit for the deck in `folder`, and whether
    HSPICE rejects it."""
    try:
        expected = expected_of(folder)
    except ValueError as error:
        return [f"the listing does not read: {error}"[:200]], False
    deck = os.path.join(folder, "deck.sp")
    result = subprocess.run([TOOL, "--list", deck], capture_output=True, timeout=120)
    has_error = result.returncode != 0
    if "rejected" in expected["extra"]:
        return [] if has_error else ["HSPICE rejects the deck, and there is no error here"], True
    found = ["HSPICE runs the deck, and there is an error here"] if has_error else []
    listing = listing_of(folder)
    rows = [line.split("\t") for line in
            result.stdout.decode("utf-8", errors="replace").splitlines()]
    resistors, totals, held, coupled, ours_at = circuit(rows, result.stderr)
    printed_at = temperatures(listing)
    if printed_at is not None and printed_at != ours_at:
        found.append(f"temp and tnom: HSPICE {printed_at}, here {ours_at}")
    printed = dict(expected["totals"], resistors=None)
    printed.update(statistics(listing))
    skipped = {name.lower() for name in expected["extra"].get("skip_value_check", [])}
    for resistor in expected["resistors"]:
        path, value = resistor["path"].lower(), resistor["value"]
        if path in skipped or value is None:
            continue
        ours = resistors.get(path)
        if path not in resistors:
            found.append(f"{path}: HSPICE {value}, no such resistor here")
        elif ours is not None and abs(ours - value) > 2e-4 * abs(value):  # (five digits)
            found.append(f"{path}: HSPICE {value}, here {ours}")
    for what, count in printed.items():
        if count is not None and totals[what] != count:
            found.append(f"{what}: HSPICE {count}, here {totals[what]}")
    if held:
        voltages = node_voltages(listing)
        for node, value in held.items():
            if node in voltages and abs(voltages[node] - value) > 1e-3 * abs(value):
                found.append(f"node {node}: HSPICE {voltages[node]}, the `.ic` here {value}")
    tables = printed_points(listing)
    for kind, lines in planned_points(rows).items():
        # (of two lines of one kind the listing has a mix: deck `two_tran_short_long`)
        if kind in tables and len(lines) == 1 and not same_points(kind, tables[kind], lines[0]):
            found.append(f"points of the .{kind}: HSPICE {tables[kind]}, here {lines[0]}"[:900])
    for name, pair in couplings(listing).items():
        if coupled.get(name) != pair:
            found.append(f"{name}: HSPICE couples {pair}, here {coupled.get(name)}")
    return found, False


def main():
    names = sys.argv[1:]
    known_folders = folders()
    decks = names or sorted(known_folders)
    with ThreadPoolExecutor(os.cpu_count()) as pool:
        results = list(pool.map(lambda name: differences(known_folders[name]), decks))
    same = rejected = known = 0
    different = []
    for deck, (found, is_rejected) in zip(decks, results):
        if deck in KNOWN and not names:
            known += 1
            if not found:
                different.append((deck, ["it is as HSPICE now: take it off KNOWN_BY_REASON"]))
        elif found:
            different.append((deck, found))
        elif is_rejected:
            rejected += 1
        else:
            same += 1
    for deck, found in different:
        print(f"--- {deck}")
        for line in found if names else found[:4]:
            print("    " + line)
    print(f"golden: {same} decks as HSPICE, {rejected} rejected as by HSPICE, "
          f"{len(different)} different, {known} known differences")
    return 1 if different else 0


if __name__ == "__main__":
    sys.exit(main())
