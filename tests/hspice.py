#!/usr/bin/env python3
"""The decks that HSPICE P-2019.06 ran, and whether netlist-db reads each one as HSPICE does.

    python3 tests/hspice.py [NAME...]          compares every deck, or these in full
    python3 tests/hspice.py unpack DIR         writes each deck as DIR/NAME/deck.sp
    python3 tests/hspice.py add TOPIC FOLDER   takes FOLDER/deck.sp and its listing, hspice.lis

A file tests/hspice/TOPIC.txt holds decks. A line `=== NAME` starts a deck and a line
`--- FILE` each of its files. The last part, `--- hspice`, has the lines of the listing that
say something (tests/listing.py). tests/hspice/run_hspice.sh makes the listing of a new deck.

For a deck that HSPICE rejects, the netlist or the circuit must have an error, and for one that
it runs, neither may have one. The circuit must have what HSPICE prints: the values of the
resistors and the sources, the nodes of each element, the counts of the nodes, the instances and
the devices, the temperatures, the inductors of a K line, and the voltage of an `.ic` in the operating point.
The tables of `.print` must have the points of the analyses, a column for each output, and the
currents of the resistors at each point. Where HSPICE stops at a point of a sweep, the circuit
of that point must have an error. The query engine must agree with the circuit on the errors,
the counts and the values of the lines.

HSPICE prints the resistance of an element as it simulates it: the value of the line, times its
`scale`, at the temperature of the element, divided by its multiplier. The circuit keeps these
apart, so they are put together here. It has no value for a resistor with a model card.
"""
import json
import os
import re
import subprocess
import sys
import tempfile
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from itertools import product
from pathlib import Path

import listing
from repo import ROOT, run, tool

TOPICS = Path(ROOT, "tests", "hspice")

# The types of devices, as `spice_elab --list` and the statistics of a listing name them
KINDS = {
    "R": "resistors", "C": "capacitors", "L": "inductors", "K": "mutual_inds", "V": "volt_srcs",
    "I": "curr_srcs", "E": "vcvs", "F": "cccs", "G": "vccs", "H": "ccvs", "D": "diodes",
    "Q": "bjts", "J": "jfets", "M": "mosfets", "P": "P elements",
    "T": "T elements", "U": "U elements", "W": "W elements", "S": "S elements",
    "B": "B elements", "N": "N elements",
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
    "HSPICE makes an S element with nodes of its own for a port with five nodes": "port_five",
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
    "HSPICE reads the name of an undefined function as an output variable (docs/HSPICE.md, "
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
    "HSPICE rejects a key that a P line does not have, and here it is kept": "probe_noxref",
    "HSPICE does not read `dc 2` after `hbac 1` (docs/KNOWN_ISSUES.md)": "rf_hbac_dc",
    "a K line can name an L line with `transformer_nt=` (docs/KNOWN_ISSUES.md)": "l_nt_of_mutual",
    "the files that an S line and its card name are not read (docs/KNOWN_ISSUES.md)":
        "sline_node_count sline_many_nodes",
    "`tempvec=` is not in the plan of a `.tran` (docs/KNOWN_ISSUES.md)": "tran_tempvec",
    "a statistical function in a top-level function that no text calls "
    "(docs/KNOWN_ISSUES.md)": "stat_func_unused",
}
KNOWN = {deck for decks in KNOWN_BY_REASON.values() for deck in decks.split()}


def decks_in(text):
    """{deck: {file: its text}} of the topic file `text`. The listing is the file `hspice`."""
    _, *parts = re.split(r"^\n=== (.+)\n", text, flags=re.M)
    decks = {}
    for name, body in zip(parts[::2], parts[1::2]):
        _, *files = re.split(r"^--- (.+)\n", body, flags=re.M)
        decks[name] = dict(zip(files[::2], files[1::2]))
    return decks


def text_of(decks):
    """The topic file with `decks`, by their names"""
    parts = ["Decks that HSPICE P-2019.06 ran, each with its listing: see tests/hspice.py\n"]
    for name, files in sorted(decks.items()):
        parts.append(f"\n=== {name}\n")
        parts += [f"--- {file}\n{text}" for file, text in files.items()]
    return "".join(parts)


def all_decks():
    """{deck: {file: its text}} of every topic"""
    decks = {}
    for topic in sorted(TOPICS.glob("*.txt")):
        decks.update(decks_in(topic.read_bytes().decode()))
    return decks


def unpack(folder):
    """Writes the files of every deck to a folder with its name in `folder`."""
    for name, files in all_decks().items():
        for file, text in files.items():
            if file != "hspice":
                path = Path(folder, name, file)
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(text.encode())


def add(topic, folder):
    """Puts the deck in `folder`, with its listing there, into the file of `topic`."""
    target = TOPICS / f"{topic}.txt"
    decks = decks_in(target.read_bytes().decode()) if target.exists() else {}
    if folder.name in all_decks().keys() - decks.keys():
        sys.exit(f"a deck {folder.name} is in the file of another topic")
    deck, raw = folder / "deck.sp", folder / "hspice.lis"
    others = sorted(path for path in folder.rglob("*")
                    if path.is_file() and path not in (deck, raw))
    files = {path.relative_to(folder).as_posix(): path.read_bytes().decode()
             for path in [deck, *others]}
    files["hspice"] = listing.trim(raw.read_text(encoding="utf-8", errors="replace"))
    decks[folder.name] = files
    text = text_of(decks)
    if decks_in(text) != decks:
        sys.exit(f"{folder}: the format holds only files of whole lines, and no line of a file "
                 "can start as the mark of a deck or of a file does")
    target.write_bytes(text.encode())


def is_near(a, b, tolerance=2e-4):
    """Whether two values are the same, as the five digits of a listing show them"""
    return a == b or abs(a - b) <= tolerance * abs(b)


def plain(name):
    """A name as the listing has it: `spice_elab` prints it as the deck writes it."""
    return re.sub(r"\\([^A-Za-z0-9\s])", r"\1", name).lower()


def values_in(row):
    """{name: number} of the parameters in the row of a device, without the expressions"""
    pairs = (param.split("=", 1) for param in row[6].lower().split())
    return {name: float(value) for name, value in pairs if not value.startswith("{")}


def line_values(row):
    """{name: number} of the row of an R, C, L, V or I element: what its line gives, before the
    temperature and the multiplier"""
    kind, text = row[0].lower(), row[4]
    if kind in "rcl":
        return {} if text == "-" else {kind: float(text) * values_in(row).get("scale", 1.0)}
    dc = re.search(r"\bdc(?:\(t=0\))?=(\S+)", text)
    ac = re.search(r"\bac=([^\s,]+),(\S+)", text)
    values = {"dc": float(dc[1])} if dc else {}
    return dict(values, ac=float(ac[1]), acphase=float(ac[2])) if ac else values


class Circuit:
    """What `spice_elab --list` prints for a deck: rows of fields."""

    def __init__(self, deck, options):
        done = subprocess.run([tool("spice_elab"), "--list", *options, deck], capture_output=True,
                              timeout=120)
        self.has_error = done.returncode != 0
        self.rows = [line.split("\t")
                     for line in done.stdout.decode("utf-8", errors="replace").splitlines()]
        self.summary = done.stderr.decode("utf-8", errors="replace")

    def temperatures(self):
        """The temperature and the nominal one"""
        rows = {row[0]: row for row in self.rows}
        return float(rows["temperature"][1]), float(rows["nominal temperature"][1])

    def counts(self):
        """{what: how many}, with the names of the statistics"""
        found = Counter(KINDS[row[0]] for row in self.rows if row[0] in KINDS)
        nodes, instances = re.search(r"(\d+) node\(s\), (\d+) instance", self.summary).groups()
        # (the top level is an instance too)
        found.update(nodes=int(nodes), instances=int(instances) - 1)
        return found

    def resistors(self):
        """[(its row, what HSPICE prints for it)]: the `m` resistors in parallel, at the temperature
        of the element. None for a value that only a model card or a simulation gives."""
        temperature, nominal = self.temperatures()
        found = []
        for row in self.rows:
            if row[0] != "R":
                continue
            values = values_in(row)
            rise = temperature + values.get("dtemp", 0.0) - nominal
            drift = 1 + values.get("tc1", 0.0) * rise + values.get("tc2", 0.0) * rise * rise
            m = float(row[5][2:])
            value = line_values(row).get("r")
            found.append((row, value * drift / m if value is not None and m != 0 else None))
        return found

    def sources(self):
        """[(name, dc, [ac magnitude, ac phase])] of the V and I lines, as HSPICE prints them: `m`
        current sources in parallel give `m` times the current. None for a `dc` with no value."""
        found = []
        for row in self.rows:
            if row[0] in ("V", "I"):
                values = line_values(row)
                m = float(row[5][2:]) if row[0] == "I" else 1.0
                found.append((plain(row[1]), values["dc"] * m if "dc" in values else None,
                              [values.get("ac", 0.0), values.get("acphase", 0.0)]))
        return found

    def element_nodes(self):
        """{element: its nodes}"""
        return {plain(row[1]): set(plain(row[2]).split()) for row in self.rows if len(row[0]) == 1}

    def analyses(self):
        """[(its row, its loops)]. A loop is the kind of its line and its points, and a point is
        [(what it changes, the value)]."""
        found = []
        for row in self.rows:
            if row[0] == "analysis":
                found.append((row, []))
            if row[0] == "loop":
                changes = row[2].split(", ")
                points = [list(zip(changes, map(float, point.split(","))))
                          for point in row[4].split(" ... ")[0].split()]
                found[-1][1].append((row[1], points))
        return found

    def currents(self, kind, changes):
        """{resistor: the current of each one with this name} in an analysis, for those between
        nodes that a V source holds, at a point where the loops change `changes`"""
        changes = dict(changes)
        if changes.get("run", 1) != 1:  # (the values of a Monte Carlo run are random)
            return {}
        volts = {"0": 0.0}
        for row in self.rows:
            plus, _, minus = row[2].partition(" ") if row[0] == "V" else ("", "", "")
            if minus != "0":
                continue
            values = line_values(row)
            if kind == "ac":
                if values.get("acphase", 0.0) == 0:
                    volts[plus] = values.get("ac", 0.0)
            elif "dc" in values and (kind == "dc" or re.fullmatch(r"dc=\S+", row[4])):
                volts[plus] = changes.get("source " + row[1], values["dc"])
        currents = {}
        for row, value in self.resistors():
            plus, minus = row[2].split()
            if value and plus in volts and minus in volts:
                current = (volts[plus] - volts[minus]) / value
                currents.setdefault(plain(row[1]), []).append(current)
        return currents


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


def planned_tables(circuit_at):
    """The tables that HSPICE must print, for each line of an analysis: {dc, ac or tran: [tables]}.
    A table is (the value of the outer loop, the points, the currents of the resistors at each).
    `circuit_at(temperature, analysis, points)` gives the circuit at a point."""
    circuit = circuit_at()
    temperatures = next(row[1:] for row in circuit.rows if row[0] == "temperature")
    if len(temperatures) == 1:
        temperatures = [None]
    planned = {}
    for number, (line, loops) in enumerate(circuit.analyses()):
        # (the times of a `.tran` without `data=` are no loop)
        has_times = line[1] == "tran" and len(line) > 2
        if line[1] not in ("dc", "ac", "tran") or not (has_times or loops):
            continue
        kind, outer = (loops[0 if has_times else 1:] + [("", [[]])])[0]
        tables = []
        for temperature, (k, changes) in product(temperatures, enumerate(outer)):
            # (the numbers of the inner loop can read what the outer one changes)
            ends = [k] if changes else []
            at_outer = circuit_at(temperature, number, ends if has_times else ["-", *ends])
            row, loops_here = at_outer.analyses()[number]
            if has_times:
                points = times_of(row)
                currents = [at_outer.currents(line[1], changes)] * len(points)
            else:
                points = [point[0][1] for point in loops_here[0][1]]
                currents = [
                    circuit_at(temperature, number, [p, *ends]).currents(line[1], changes + point)
                    for p, point in enumerate(loops_here[0][1])]
                if line[1] == "tran" and points[0] > 0:  # (`.tran data=` starts at 0)
                    points.insert(0, 0.0)
                    currents.insert(0, currents[0])
            shown = k + 1 if kind == "data" else changes[0][1] if changes else None
            tables.append((shown, points, currents))
        planned.setdefault(line[1], []).append(tables)
    return planned


def outputs_in(circuit, kind):
    """How many outputs the `.print` lines have for the analysis `kind`, or None with a wildcard"""
    outputs = [output for row in circuit.rows if row[:2] == ["print", kind] for output in row[2:]]
    return None if any(re.search(r"\(.*[*?].*\)", output) and "'" not in output
                       for output in outputs) else len(outputs)


def table_differences(kind, printed, planned, outputs):
    """The differences between the tables `printed` for `kind` and those `planned`. The listing
    has one table or more for each, with other columns: `outputs` in all."""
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


def circuit_differences(run, circuit):
    """The differences between the first run of a listing and the circuit of the deck"""
    found = []

    def check(what, printed, ours, is_same):
        if not is_same:
            found.append(f"{what}: HSPICE {printed}, here {ours}")

    printed, ours = listing.temperatures(run), circuit.temperatures()
    check("temp and tnom", printed, ours, printed in (None, ours))
    resistors = [(plain(row[1]), value) for row, value in circuit.resistors()]
    for name, printed in listing.values(run, "resistors", "r value"):
        ours = [value for path, value in resistors if listing.is_name(name, path)]
        check(name, printed, ours, any(value is None or is_near(value, printed) for value in ours))
    sources = circuit.sources()
    for name, printed in (listing.values(run, "voltage sources", "volts") +
                          listing.values(run, "current sources", "current")):
        ours = [dc for path, dc, _ in sources if listing.is_name(name, path)]
        check(name, printed, ours, any(dc is not None and is_near(dc, printed) for dc in ours))
    for name, *printed in listing.ac_values(run):
        ours = [ac for path, _, ac in sources if listing.is_name(name, path)]
        check(f"the ac of {name}", printed, ours,
              any(all(map(is_near, ac, printed)) for ac in ours))
    nodes = circuit.element_nodes()
    for name, printed in listing.element_nodes(run).items():
        check(f"the nodes of {name}", sorted(printed), sorted(nodes.get(name, ())),
              printed == nodes.get(name))
    printed, ours = listing.counts(run), circuit.counts()
    if any(ours[KINDS[letter]] for letter in "USB"):
        printed.pop("nodes", None)  # (HSPICE makes nodes of its own for these elements)
    for what in [*KINDS.values(), *(printed.keys() & {"nodes", "instances"})]:
        check(what, printed[what], ours[what], printed[what] == ours[what])
    voltages = listing.voltages(run)
    for row in circuit.rows:
        if row[0] == "ic" and plain(row[1]) in voltages:
            printed, ours = voltages[plain(row[1])], float(row[2])
            check(f"the `.ic` of {row[1]}", printed, ours, is_near(printed, ours, 1e-3))
    coupled = {plain(row[1]): plain(row[4]).partition(" k=")[0]
               for row in circuit.rows if row[0] == "K"}
    for name, printed in listing.couplings(run).items():
        check(name, printed, coupled.get(name), printed == coupled.get(name))
    return found


INFINITY = "the value is infinity"  # of `C1 a b infinity` in an answer of the query engine


def query_differences(deck, circuit):
    """The differences between the circuit and the answers of the query engine"""
    ours = {}
    for row in circuit.rows:
        if row[0] in tuple("RCLVI"):
            ours.setdefault(row[1], []).append(line_values(row))
    asked = ["summary", *(f"resolve_element\t{name}" for name in ours)]
    summary, *answers = map(json.loads, run("spice_query", [], deck, asked=asked)[:-1])
    if bool(summary["errors"]) != circuit.has_error:
        return [f"the query engine has {summary['errors']} errors, the circuit "
                f"{'one' if circuit.has_error else 'none'}"]
    if circuit.has_error:
        return []
    found = [] if len(answers) == len(ours) else ["the query engine does not answer"]
    counts = [sum((summary["expanded_devices"] or {}).values()) +
              sum((summary["expanded_parasitics"] or {}).values()), summary["expanded_instances"]]
    expected = [sum(row[0] in KINDS for row in circuit.rows), circuit.counts()["instances"]]
    if counts != expected:
        found.append(f"devices and instances: the query engine {counts}, the circuit {expected}")
    for (name, lines), answer in zip(ours.items(), answers):
        if "HSPICE" in answer.get("error", {}).get("message", ""):
            continue  # (HSPICE does not find the element by its name, and the answer says why)
        # (JSON has no infinity)
        values = {param["name"].lower(): float("inf") if param["unresolved"] == INFINITY
                  else param["value"] for param in answer.get("params", ())}
        # (two elements can have one name)
        if "error" in answer or not any(
                all(values.get(key) is not None and is_near(values[key], value, 1e-12)
                    for key, value in line.items()) for line in lines):
            found.append(f"{name}: the query engine gives {answer}, the circuit {lines}"[:900])
    return found


def differences(deck, text):
    """The differences between HSPICE and netlist-db for the file `deck` with the listing `text`,
    and whether HSPICE rejects the deck."""
    circuits = {}  # by the options of `spice_elab`

    def circuit_at(temperature=None, analysis=0, points=()):
        options = ("--temp", str(temperature)) if temperature is not None else ()
        options += ("--at", f"{analysis}:{','.join(map(str, points))}") if points else ()
        if options not in circuits:
            circuits[options] = Circuit(deck, options)
        return circuits[options]

    circuit = circuit_at()
    planned = {} if circuit.has_error else planned_tables(circuit_at)
    in_error = [" ".join(options) for options, at in circuits.items() if at.has_error]
    found = query_differences(deck, circuit)
    if listing.is_rejected(text):
        found += [] if in_error else ["HSPICE rejects the deck, and there is no error here"]
        return found, True
    run = listing.first_run(text)
    found += [f"HSPICE runs the deck, and there is an error here {options}" for options in in_error]
    found += circuit_differences(run, circuit)
    tables = listing.tables(run)
    for kind, lines in planned.items():
        # (of two lines of one kind the listing has a mix: deck `two_tran_short_long`)
        if kind in tables and len(lines) == 1:
            found += table_differences(kind, tables[kind], lines[0], outputs_in(circuit, kind))
    return found, False


def compare(names):
    """Compares the decks `names`, or all, and prints what differs. Gives the exit status."""
    listings = {name: files["hspice"] for name, files in all_decks().items()}
    if unknown := set(names) - listings.keys():
        sys.exit(f"no deck {', '.join(sorted(unknown))}")
    # (HSPICE ends with no output for some decks: there is nothing to compare)
    decks = [name for name in names or listings if listings[name]]
    with tempfile.TemporaryDirectory() as folder, ThreadPoolExecutor(os.cpu_count()) as pool:
        unpack(folder)
        results = dict(zip(decks, pool.map(
            lambda name: differences(os.path.join(folder, name, "deck.sp"), listings[name]),
            decks)))
    same = rejected = known = different = 0
    for name, (found, is_rejected) in sorted(results.items()):
        if name in KNOWN and not names:
            known += 1
            found = [] if found else ["it is as HSPICE now: take it off KNOWN_BY_REASON"]
        elif is_rejected:
            rejected += not found
        else:
            same += not found
        if found:
            different += 1
            print("\n    ".join([f"--- {name}", *(found if names else found[:4])]))
    print(f"hspice: {same} decks as HSPICE, {rejected} rejected as by HSPICE, "
          f"{different} different, {known} known differences")
    return 1 if different else 0


def main():
    arguments = sys.argv[1:]
    if arguments[:1] == ["unpack"] and len(arguments) == 2:
        unpack(arguments[1])
    elif arguments[:1] == ["add"] and len(arguments) == 3:
        add(arguments[1], Path(arguments[2]).resolve())
    else:
        return compare(arguments)
    return 0


if __name__ == "__main__":
    sys.exit(main())
