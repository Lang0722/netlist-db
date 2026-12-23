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
`.dc`, an `.ac` and a `.tran` must have the points of the analyses and a column for each output
that the circuit has, and the currents of the resistors there must be those of the circuit at
each point (`--at`). Where HSPICE stops at a point of a sweep, the circuit of that point must
have an error.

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
from itertools import product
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
    "the listing does not count the instance of a subckt that is in a `.prot` region":
        "prot_kinds prot_subckt",
    "HSPICE merges two instances between the same nodes: its values are those of both":
        "nr_port_gnd_nested_pass",
    "two nodes of two instances have the same full name, and are one node in HSPICE "
    "(docs/KNOWN_ISSUES.md)": "node_dotted_two_splits_a node_dotted_two_splits_b",
    "HSPICE makes nodes in a MOSFET for its drain and source resistance": "mos_positional_all",
    "HSPICE reads the word before the model name of a C line as a node":
        "cap_name_model cap_value_model",
    "HSPICE leaves a time out of its table for the second point of the sweep": "tran_data_sweep",
    "HSPICE reads the output lines in a body in each instance; here they are a warning, and only "
    "those of the top level are read": "out_in_a_body",
    "a MOSFET has no `gm()` in HSPICE; here nothing checks which values an element has":
        "out_mos_gm",
    "the heading of the `.op` has the last temperature of a `.data` block, and its values are "
    "those of the temperature of the deck": """
        op_after_data_temp point_data_temp_defined_after point_data_temp_of_param
        point_data_temper_of_param point_temp_column_as_param""",
    # ---- faults of HSPICE
    "a sweep with steps and `uic` runs points that the line does not have":
        "point_ic_element point_uic_sweep point_uic_temp point_uic_three",
    "the first value of an inner parameter loop is late by one point of the outer loop": """
        point_inner_param_start point_inner_poi point_inner_poi_three point_inner_start_down""",
    "the numbers of an inner temperature loop do not follow the outer loop":
        "point_inner_temp point_inner_temp_three",
    # ---- choices
    "`dec` from a value below 0 gives points in HSPICE that are no decades: an error here":
        "dc_dec_cross dc_dec_negative",
    "in HSPICE a `\\` joins the blank after it to the name; the tools that write `\\name\\ ` mean "
    "the end of the name": "name_backslash_end",
    "a `.param` item with no value is a warning, so that the deck keeps its other values (a "
    "choice of the owner)": "cdl_header pn_alone pn_between pn_eq_end pn_eq_next pn_plus_line",
    "an element line in a `.control` block: HSPICE does not know the block and has the element; "
    "here the block is text for ngspice, with an error": "control_elements",
    "HSPICE passes over a `'` with nothing after it, and over the text after `.ends`; here an "
    "error, since it is a typing mistake": "quote_open_element quote_open_ends quote_open_tran",
    "HSPICE reads a `dc` after the repeat of a PWL; here, as in HSPICE after any other function, "
    "it is an error": "pwl_repeat_dc",
    "HSPICE reads the name of an undefined function as an output variable (golden/NOTES.md, "
    "`.param` functions)": "func_nested_global",
    "HSPICE reads the second word of `.ic v(n,0)=0.1` as the value of `n`, with a warning; here "
    "an error, since the line does not mean that": "ic_two_nodes ic_two_nodes_number",
    "HSPICE reads `2k(3)` as `2k (3)`, and in quotes it passes over a `#` or a `:` after a "
    "number; here an error, since it is a typing mistake":
        "param_quoted_colon param_quoted_hash r_number_paren r_number_paren_tc",
    "with a word after `.prot`, HSPICE leaves out the elements of the region, and it adds the `+` "
    "lines after `.prot` to the statement before; here such text is an error":
        "prot_plus prot_word_params prot_words",
    # ---- to correct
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
    "`dmod 2.5.1` on a D line is read as `sub 1n4148` is, the name of a model that starts with a "
    "digit": "d_area_points",
    "a P line is kept as written, with a warning (docs/KNOWN_ISSUES.md)": "probe_noxref",
    "`tempvec=` is not in the plan of a `.tran` (docs/KNOWN_ISSUES.md)": "tran_tempvec",
    "a statistical function in a top-level function that no text calls "
    "(docs/KNOWN_ISSUES.md)": "stat_func_unused",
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
    parallel, times the `scale` of the line, at the temperature of the element. None for an
    `m` of 0, which is an error."""
    params = {}
    for param in fields[6].lower().split():
        name, _, value = param.partition("=")
        if not value.startswith("{"):
            params[name] = float(value)
    rise = temperature + params.get("dtemp", 0.0) - nominal
    drift = 1 + params.get("tc1", 0.0) * rise + params.get("tc2", 0.0) * rise * rise
    m = float(fields[5][2:])
    return float(fields[4]) * params.get("scale", 1.0) * drift / m if m else None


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


def printed_tables(listing):
    """The tables of the first run, in the order of the listing: {dc, ac or tran: [(the point
    of the outer loop, the points in the first column, {resistor: its currents there}, how many
    outputs it has)]}"""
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
        _, kinds, names, *rows = [row.split() for row in iter(lambda: next(lines), "y")]
        rows = [row for row in rows if row]
        # `v(a,b)` has a second row of names, with no word for the first column
        if len(rows) > 1 and len(rows[0]) < len(rows[1]):
            del rows[0]
        columns = [[lis2json.parse_value(word) for word in column] for column in zip(*rows)]
        currents = {name.lower(): column
                    for what, name, column in zip(kinds[1:], names, columns[1:])
                    if what == "current" and re.match(r"(.*\.)?r", name.lower())}
        tables.setdefault(kind, []).append(
            (outer, columns[0] if columns else [], currents, len(names)))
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


def analyses_in(rows):
    """The analyses in the output of `spice_elab --list`: [(its row, its loops)], a loop with
    the kind of its line and its points, each [(what it changes, the value)]"""
    found = []
    for row in rows:
        if row[0] == "analysis":
            found.append((row, []))
        if row[0] == "loop":
            changes = row[2].split(", ")
            points = [list(zip(changes, map(float, point.split(","))))
                      for point in row[4].split(" ... ")[0].split()]
            found[-1][1].append((row[1], points))
    return found


def planned_tables(circuit_at, rows):
    """What `printed_tables` must give, for each line of a kind: {kind: [tables]}. `rows`: the
    output of `spice_elab`; `circuit_at(temperature, analysis, points)`: that at a point"""
    temperatures = next(row[1:] for row in rows if row[0] == "temperature")
    if len(temperatures) == 1:
        temperatures = [None]
    planned = {}
    for number, (line, loops) in enumerate(analyses_in(rows)):
        # (the times of a `.tran` without `data=` are no loop)
        has_times = line[1] == "tran" and len(line) > 2
        if line[1] not in TABLES.values() or not (has_times or loops):
            continue
        kind, outer = (loops[0 if has_times else 1:] + [("", [[]])])[0]
        tables = []
        for temperature, (k, changes) in product(temperatures, enumerate(outer)):
            # (the numbers of the inner loop can read what the outer one changes)
            ends = [k] if changes else []
            at_outer = circuit_at(temperature, number, ends if has_times else ["-", *ends])
            row, loops_here = analyses_in(at_outer)[number]
            if has_times:
                points = times_of(row)
                currents = [currents_in(at_outer, line[1], changes)] * len(points)
            else:
                points = [point[0][1] for point in loops_here[0][1]]
                currents = [currents_in(circuit_at(temperature, number, [p, *ends]), line[1],
                                        changes + point)
                            for p, point in enumerate(loops_here[0][1])]
                if line[1] == "tran" and points[0] > 0:  # (`.tran data=` starts at 0)
                    points.insert(0, 0.0)
                    currents.insert(0, currents[0])
            shown = k + 1 if kind == "data" else changes[0][1] if changes else None
            tables.append((shown, points, currents))
        planned.setdefault(line[1], []).append(tables)
    return planned


def currents_in(rows, kind, changes):
    """{path: the current in an analysis of each resistor with it} for those between nodes that a
    V source holds, at a point where the loops change `changes`"""
    changes = dict(changes)
    if changes.get("run", 1) != 1:  # (the values of a Monte Carlo run are random)
        return {}
    volts = {"0": 0.0}
    for row in rows:
        plus, _, minus = row[2].partition(" ") if row[0] == "V" else ("", "", "")
        if minus != "0":
            continue
        values = dict(word.partition("=")[::2] for word in row[4].split())
        if kind == "ac":
            size, _, phase = values.get("ac", "0,0").partition(",")
            if float(phase or 0) == 0:
                volts[plus] = float(size)
        elif "dc" in values and (kind == "dc" or len(values) == 1):
            volts[plus] = changes.get("source " + row[1], float(values["dc"]))
    at = temperatures_in(rows)
    currents = {}
    for row in rows:
        ends = row[2].split() if row[0] == "R" and row[4] != "-" else [""]
        value = resistance(row, *at) if all(end in volts for end in ends) else None
        if value:
            current = (volts[ends[0]] - volts[ends[1]]) / value
            currents.setdefault(plain(row[1]), []).append(current)
    return currents


def outputs_in(rows, kind):
    """How many outputs the `.print` lines have for the analysis `kind`, or None with a wildcard"""
    outputs = [output for row in rows if row[:2] == ["print", kind] for output in row[2:]]
    return None if any(re.search(r"\(.*[*?].*\)", output) and "'" not in output
                       for output in outputs) else len(outputs)


def table_differences(kind, printed, planned, outputs):
    """The differences between the tables `printed` for `kind` and those `planned`. The listing
    has one table or more for each, with other columns: `outputs` in all."""
    def is_near(a, b):
        return a == b or abs(a - b) <= 2e-4 * abs(b)  # (five digits)

    def has_points(table, plan):
        shown, points = table[0], plan[1]
        if kind == "tran" and (table[1][-1:] == [0.0] or len(table[1]) < len(points)):
            # HSPICE can print 0 for the last time, or nothing (`tran_five_past`, `tran_uneven_end`)
            points = points[:-1] + table[1][len(points) - 1:]
        return (shown is None or plan[0] is None or is_near(shown, plan[0])) and len(
            table[1]) == len(points) and all(map(is_near, table[1], points))

    copies, rest = divmod(len(printed), len(planned))
    pairs = [] if rest else [(table, planned[k // copies]) for k, table in enumerate(printed)]
    if rest or not all(has_points(*pair) for pair in pairs):
        return [f"points of the .{kind}: HSPICE {[table[:2] for table in printed]}, "
                f"here {[table[:2] for table in planned]}"[:900]]
    found = []
    columns = sum(table[3] for table in printed) // len(planned)
    if outputs is not None and columns != outputs:
        found.append(f"outputs of the .{kind}: HSPICE {columns}, here {outputs}")
    for (_, points, printed_currents, _), (shown, _, currents) in pairs:
        for name, column in printed_currents.items():
            for point, value, ours in zip(points, column, currents):
                if name in ours and not any(is_near(value, current) for current in ours[name]):
                    found.append(f"i({name}) of the .{kind} at {point}" +
                                 (f" and {shown}" if shown is not None else "") +
                                 f": HSPICE {value}, here {ours[name]}")
    return found


def plain(name):
    """A name as the listing has it: `spice_elab` prints it as the deck writes it."""
    return re.sub(r"\\([^A-Za-z0-9\s])", r"\1", name).lower()


def temperatures_in(rows):
    """The temperature of the circuit in `rows`, and the nominal one"""
    return tuple(next(float(row[1]) for row in rows if row[0] == name)
                 for name in ("temperature", "nominal temperature"))


def resistors_in(rows):
    """{path: the value / m of each resistor with it, or None for one that only its model card
    gives}. Two instances can have one name (an X line named `xa.xb`): HSPICE gives it to the
    one that it creates first."""
    at = temperatures_in(rows)
    found = {}
    for row in rows:
        if row[0] == "R":
            value = resistance(row, *at) if row[4] != "-" else None
            found.setdefault(plain(row[1]), []).append(value)
    return found


def circuit(rows, counts):
    """The circuit in the `rows` of `spice_elab --list`: the totals, {node: voltage} of the
    `.ic` lines, and {K line: its two inductors}. `counts`: what it has on stderr."""
    held = {}
    coupled = {}
    totals = dict.fromkeys(KINDS.values(), 0)
    for fields in rows:
        if fields[0] == "ic":
            held[plain(fields[1])] = float(fields[2])
        if len(fields) < 6 or fields[0] not in KINDS:
            continue
        totals[KINDS[fields[0]]] += 1
        if fields[0] == "K":
            coupled[plain(fields[1])] = plain(fields[4]).partition(" k=")[0]
    # (the last line on stderr has the counts; the top level is an instance too)
    counts = re.search(rb"(\d+) node\(s\), (\d+) instance\(s\)", counts)
    totals["nodes"] = int(counts.group(1))
    totals["subckt_instances"] = int(counts.group(2)) - 1
    return totals, held, coupled


def differences(folder):
    """The differences between HSPICE and the circuit for the deck in `folder`, and whether
    HSPICE rejects it."""
    try:
        expected = expected_of(folder)
    except ValueError as error:
        return [f"the listing does not read: {error}"[:200]], False
    runs = {}  # {the options of `spice_elab`: its run}

    def circuit_at(temperature=None, analysis=0, points=()):
        options = ["--temp", str(temperature)] if temperature is not None else []
        options += ["--at", f"{analysis}:{','.join(map(str, points))}"] if points else []
        done = runs.get(tuple(options))
        if done is None:
            done = subprocess.run([TOOL, "--list", *options, os.path.join(folder, "deck.sp")],
                                  capture_output=True, timeout=120)
            runs[tuple(options)] = done
        lines = done.stdout.decode("utf-8", errors="replace").splitlines()
        return [line.split("\t") for line in lines]

    rows = circuit_at()
    has_error = runs[()].returncode != 0
    planned = {} if has_error else planned_tables(circuit_at, rows)
    in_error = [" ".join(options) for options, done in runs.items() if done.returncode != 0]
    if "rejected" in expected["extra"]:
        return [] if in_error else ["HSPICE rejects the deck, and there is no error here"], True
    found = [f"HSPICE runs the deck, and there is an error here {options}" for options in in_error]
    listing = listing_of(folder)
    resistors, ours_at = resistors_in(rows), temperatures_in(rows)
    totals, held, coupled = circuit(rows, runs[()].stderr)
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
        if path not in resistors:
            found.append(f"{path}: HSPICE {value}, no such resistor here")
        elif not any(ours is None or abs(ours - value) <= 2e-4 * abs(value)  # (five digits)
                     for ours in resistors[path]):
            found.append(f"{path}: HSPICE {value}, here {resistors[path]}")
    for what, count in printed.items():
        if count is not None and totals[what] != count:
            found.append(f"{what}: HSPICE {count}, here {totals[what]}")
    if held:
        voltages = node_voltages(listing)
        for node, value in held.items():
            if node in voltages and abs(voltages[node] - value) > 1e-3 * abs(value):
                found.append(f"node {node}: HSPICE {voltages[node]}, the `.ic` here {value}")
    tables = printed_tables(listing)
    for kind, lines in planned.items():
        # (of two lines of one kind the listing has a mix: deck `two_tran_short_long`)
        if kind in tables and len(lines) == 1:
            found += table_differences(kind, tables[kind], lines[0], outputs_in(rows, kind))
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
