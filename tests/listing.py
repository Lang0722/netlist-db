"""The listings of HSPICE P-2019.06.

`trim` makes the text that the files of tests/hspice/ keep: the lines that say what HSPICE read
and what it computed. The other functions read such a text for tests/hspice.py. They take its
first run, since the runs after it are those of `.alter`.
"""
import re
from collections import Counter

# What says nothing about the deck, in parts: the banner, the title after a heading, the syntax
# that follows an error, the tables of the model cards, the times, and a summary of the blocks
_PARTS = re.compile("|".join((
    r"\A.*?Start time:.*?\n",
    r"^ \*{6} *\n.*?\n",
    r"^(?:Syntax reference:|Source Files|new block partition).*?\n\s*\n",
    r"^ \*{6} \w+ +model parameters .*?(?=^ \*{6} |^ +\*\*\w+\*\*|^ L\d+: Fatal)",
    r"^  \*{6}  Runtime Statistics .*?job ended .*?\n",
    r"^  \*{6}  Summary of Possible Problems .*?\n\s*\n",
)), re.M | re.S)

# ... and in single lines, by how they start
_LINES = re.compile(r"\s*(?:" + "|".join((
    r"[\s*]*$",
    r".* [\d.]+ (?:cpu sec|sec|Mb|Mbytes|seconds)\b",
    r"Resource Usage",
    r"1?\*+ (?:HSPICE --|Advanced Analog Library|job concluded)",
    r"\*+ +(?:HSPICE Threads|Circuit Statistics|job statistics summary|option summary)",
    r"(?:Command Line|Available|Actual) .*Count +:",
    r"runlvl *=",
    r"\*+ circuit name directory|circuit number to circuit name|0 main circuit",
    r"circuit parameter definitions|parameter +=",
    r"scientific notation:|[am]=10\*\*|constants +-|[\d.]+ +[\d.]+e-21 ",
    r"\*+ operating point status is \w+ +simulation time is +0\. *$",
    r"\*\*info\*\* dc convergence successful at Newton-Raphson",
    r"node +=voltage",
    r"subckt *$",
    r"power |total voltage source power",
)) + ")")


def _counts(rows):
    """The counts of the `Circuit Statistics` in one line, without those that are 0."""
    counts = re.findall(r"# (\w[\w ]*?) *= *([1-9]\d*)", rows[0])
    return "  " + " ".join(f"# {name} = {count}" for name, count in counts) + "\n"


def trim(text):
    """The lines of the raw listing `text` that say something about its deck."""
    text = _PARTS.sub("", text.replace("\r", "").replace("\0", ""))
    text = re.sub(r"(?:^  # .*\n)+", _counts, text, flags=re.M)
    return "".join(line.rstrip() + "\n" for line in text.splitlines() if not _LINES.match(line))


def is_rejected(text):
    """Whether HSPICE stopped at an error, in any run."""
    return "job aborted" in text


def first_run(text):
    """The part of the trimmed listing `text` about the first run: its counts are the last line."""
    return re.match(r"(?:.*?^  # .*?\n|.*)", text, re.M | re.S)[0]


def number(word):
    """The value of `word`, a number with the suffix of its unit: `1.0000k`."""
    exponents = {"a": -18, "f": -15, "p": -12, "n": -9, "u": -6, "m": -3, "k": 3, "x": 6, "g": 9,
                 "t": 12}
    exponent = exponents.get(word[-1])
    return float(word) if exponent is None else float(f"{word[:-1]}e{exponent}")


_INSTANCE = r" +(\d+) +(\S*)\.\s+\S+\s+\S+\n"


def instances(run):
    """{number: path} of the instances. Where two have one path, HSPICE prints `.` for the last
    number, and the paths of others can be off by a row: then all are None."""
    rows = re.search(rf"(?<= multiplier\n)(?:{_INSTANCE})+", run)
    paths = dict(re.findall(_INSTANCE, rows[0] if rows else ""))
    return dict.fromkeys(paths) if "" in paths.values() else paths


def _full_name(paths, name):
    """The name with its path, `x1.n`, of `1:n`. None where the path is not known."""
    instance, _, name = name.partition(":")
    if instance == "0":
        return name
    return paths[instance] and f"{paths[instance]}.{name}"


def _operating_point(run):
    """The part about the first operating point. A swept analysis prints one for each point."""
    found = re.search(r"operating point information (.*?)(?=^ \*{6} |\Z)", run, re.M | re.S)
    return found[1] if found else ""


def temperatures(run):
    """(the temperature, the nominal one) of the operating point, or None"""
    found = re.match(r"tnom= *(\S+) temp= *(\S+)", _operating_point(run))
    return found and (float(found[2]), float(found[1]))


# The names in the statistics of a run with `.option sim_dspf`, `transformer_nt=` or `vmrf`,
# where they are not those of the other runs
_OTHER_NAMES = {"resistor": "resistors", "capacitor": "capacitors", "inductor": "inductors",
                "vsrc": "volt_srcs", "nmos": "mosfets", "pmos": "mosfets"}


def counts(run):
    """{what: how many} of the deck, 0 for a type of device that HSPICE does not name. No `nodes`
    and no `instances` where HSPICE does not count them."""
    found = Counter()
    if table := re.search(r"^Netlist Statistics\nType +Count\n((?:\w+ +\d+\n)+)", run, re.M):
        for name, count in re.findall(r"(\w+) +(\d+)", table[1]):
            found[_OTHER_NAMES.get(name, name)] += int(count)
        return found
    for name, count in re.findall(r"# (\w[\w ]*?) = (\d+)", run):
        found[name] = int(count)
    # (it puts a resistor at a source that drives nothing)
    found["resistors"] -= run.count("terminated to 1 meg resistor")
    found["instances"] = len(instances(run))
    return found


def is_name(printed, name):
    """Whether the element `name` can be the one that HSPICE prints as `printed`: it prints 8
    characters of a name, and None is an instance that it does not name."""
    if printed is None or name == printed:
        return True
    is_cut = len(printed.rpartition(".")[2]) == 8
    return is_cut and name.startswith(printed) and "." not in name[len(printed):]


def values(run, kind, label):
    """[(name, value)] of the rows `label` for the elements `kind` in the operating point:
    `resistors` and `r value`, `voltage sources` and `volts`"""
    paths = instances(run)
    tables = re.findall(rf"^ \*{{4}} {kind}\n((?: .*\n)+?)(?= \*|\Z)", _operating_point(run), re.M)
    rows = re.findall(rf"^ element +(.*)\n(?:  .*\n)*?  {label} +(.*)", "\n".join(tables), re.M)
    return [(_full_name(paths, name), number(value))
            for names, values in rows for name, value in zip(names.split(), values.split())]


def ac_values(run):
    """[(name, magnitude, phase)] of the sources, of `.option list`"""
    table = re.search(r"^ \*{4} independent sources\n(.*?)(?=^ \*|\Z)", run, re.M | re.S)
    rows = [row.split() for row in table[1].splitlines()[1:]] if table else []
    return [(row[0], number(row[4]), number(row[5])) for row in rows if len(row) == 7]


def voltages(run):
    """{node: its voltage} of the operating point"""
    paths = instances(run)
    rows = "\n".join(re.findall(r"^ \+(.*)", _operating_point(run), re.M))
    return {_full_name(paths, name): number(value)
            for name, value in re.findall(r"(\d+:\S+) *= *(\S+)", rows)}


def couplings(run):
    """{K line: its two inductors}, of `.option list`"""
    paths = instances(run)
    table = re.search(r"^ +name +coupled +inductors .*\n((?:(?: +\S+){5}\n)+)", run, re.M)
    rows = [row.split() for row in table[1].splitlines()] if table else []
    return {_full_name(paths, line): f"{_full_name(paths, a)} {_full_name(paths, b)}"
            for line, a, b, *_ in rows}


def element_nodes(run):
    """{element: its nodes} of the table that `.option node` prints: a row for each node, with the
    terminals on it (`x1.m1:d`) in columns, the first at 18."""
    found = {}
    table = re.search(r"^ \*{6} element node table\n(.*?)(?=^ \*{4}|\Z)", run, re.M | re.S)
    node = None
    for line in table[1].splitlines() if table else []:
        row = re.match(r" (\S*) +(?<=^.{18})(\S.*)", line)
        if not row:
            continue
        node = row[1] or node
        for word in row[2].split():
            found.setdefault(word.partition(":")[0], set()).add(node)
    return found


_ANALYSES = {"dc transfer curves": "dc", "ac analysis": "ac", "transient analysis": "tran"}


def tables(run):
    """{dc, ac or tran: its tables of `.print`}. A table is (the value of the outer loop, the
    points in the first column, {resistor: its currents there}, how many outputs it has)."""
    found = {}
    kind = outer = None
    lines = iter(run.splitlines())
    for line in lines:
        if heading := re.search(r"\*{6} (.*?) +tnom=", line):
            kind = _ANALYSES.get(heading[1])
        if point := re.match(r" *\*{3} .*= *(\S+) *\*{3}$", line):
            outer = number(point[1])
        if line != "x":
            continue
        kinds, names, *rows = [row.split() for row in iter(lambda: next(lines), "y")]
        # `v(a,b)` has a second row of names, with no word for the first column
        if len(rows) > 1 and len(rows[0]) < len(rows[1]):
            del rows[0]
        points, *columns = [[number(word) for word in column] for column in zip(*rows)] or [[]]
        currents = {name: column for what, name, column in zip(kinds[1:], names, columns)
                    if what == "current" and re.match(r"(.*\.)?r", name)}
        found.setdefault(kind, []).append((outer, points, currents, len(names)))
    return found
