#!/usr/bin/env python3
"""Write docs/DEPENDENCIES.md: the dependency graphs of the workspace.

usage: python3 scripts/dep_graph.py [--check]

The file holds, as Mermaid diagrams (GitHub renders them):
- the crates of the workspace and the external crates each one uses, read
  from `cargo metadata`;
- for each crate, which of its top-level modules use which, read from the
  `use` lines and the `crate::`/`super::` paths of the source;
- the same inside each module that is a folder.

Test code is left out (files named `tests.rs`, folders named `tests`, and
`#[cfg(test)]` modules at the end of a file). Two kinds of use are not
drawn: a call of a method that another module adds to a shared type
(`impl Netlist` in `query/src`, `impl Scope` in `src/eval`), which no `use`
line shows, and the use, by a module of a folder, of an item that the root
file of that folder holds (`super::X`).

`--check` writes nothing and exits 1 if the file is not up to date.
"""
import json
import os
import re
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "docs", "DEPENDENCIES.md")

# crate name -> (source folder, heading)
CRATES = {
    "netlist-db": ("src", "the parser and the model selector"),
    "netlist-query": ("query/src", "the query tool"),
    "netlist-expr": ("expr/src", "numbers and expressions"),
    "netlist-macros": ("macros/src", "the `Builder` derive"),
}


def strip_code(text):
    """`text` without comments, string literals and trailing test modules."""
    cut = re.search(r"^#\[cfg\(test\)\]\s*\n(pub(\([a-z]+\))? )?mod \w+ \{", text, re.M)
    if cut:
        text = text[: cut.start()]
    text = re.sub(r"//[^\n]*", "", text)
    text = re.sub(r"/\*.*?\*/", "", text, flags=re.S)
    text = re.sub(r'"(?:\\.|[^"\\])*"', '""', text)
    return text


def modules_of(src):
    """The modules of the crate in `src`: path tuple -> file."""
    mods = {}
    for folder, dirs, files in os.walk(os.path.join(ROOT, src)):
        dirs[:] = [d for d in dirs if d != "tests"]
        for name in files:
            if not name.endswith(".rs") or name == "tests.rs":
                continue
            rel = os.path.relpath(os.path.join(folder, name), os.path.join(ROOT, src))
            parts = rel[:-3].split(os.sep)
            if parts[-1] in ("mod", "lib"):
                parts = parts[:-1]
            mods[tuple(parts)] = os.path.join(folder, name)
    return mods


def expand(tree):
    """The paths of a `use` tree: `a::{b, c::d}` -> [`a::b`, `a::c::d`]."""
    tree = tree.strip()
    depth = 0
    for i, ch in enumerate(tree):
        if ch == "{":
            if depth == 0:
                prefix, start = tree[:i], i
            depth += 1
        elif ch == "}":
            depth -= 1
            if depth == 0:
                inner = tree[start + 1 : i]
                parts, level, last = [], 0, 0
                for j, c in enumerate(inner):
                    level += c == "{"
                    level -= c == "}"
                    if c == "," and level == 0:
                        parts.append(inner[last:j])
                        last = j + 1
                parts.append(inner[last:])
                return [p for part in parts if part.strip() for p in expand(prefix + part)]
    return [re.sub(r"\s+as\s+\w+$", "", tree)]


def paths_in(code):
    """Every path of `code` that starts at `crate`, `super` or `self`."""
    found = []
    for use in re.finditer(r"\buse\s+([^;]+);", code):
        found += expand(re.sub(r"\s+", " ", use.group(1)))
    found += re.findall(r"\b((?:crate|super)(?:::\w+)+)", code)
    return [p.replace(" ", "") for p in found]


def target(path, here, mods):
    """The module that `path`, written in module `here`, names, or None."""
    segs = path.split("::")
    if segs[0] == "crate":
        at, segs = (), segs[1:]
    elif segs[0] in ("super", "self"):
        at = here
        while segs and segs[0] in ("super", "self"):
            if segs[0] == "super":
                at = at[:-1]
            segs = segs[1:]
    else:
        return None
    for seg in segs:
        if at + (seg,) in mods:
            at += (seg,)
        else:
            break
    return at


def crate_edges(src):
    """(modules, edges between modules) of the crate in `src`."""
    mods = modules_of(src)
    edges = set()
    for here, file in mods.items():
        with open(file, encoding="utf-8") as f:
            code = strip_code(f.read())
        for path in paths_in(code):
            to = target(path, here, mods)
            if to is not None and to != here:
                edges.add((here, to))
    return mods, edges


def view(mods, edges, parent):
    """The graph of the children of module `parent`: nodes and edges, with
    every deeper module counted as the child it is in."""
    depth = len(parent) + 1

    def child(m):
        return m[:depth] if len(m) >= depth and m[: depth - 1] == parent else None

    nodes = sorted({child(m) for m in mods if child(m)})
    shown = set()
    for a, b in edges:
        ca, cb = child(a), child(b)
        if ca and cb and ca != cb:
            shown.add((ca, cb))
    return nodes, sorted(shown)


def cycles(nodes, edges):
    """The groups of nodes that depend on each other (Tarjan)."""
    out, index, low, on, stack, groups = {}, {}, {}, set(), [], []
    for a, b in edges:
        out.setdefault(a, []).append(b)

    def visit(v):
        index[v] = low[v] = len(index)
        stack.append(v)
        on.add(v)
        for w in out.get(v, []):
            if w not in index:
                visit(w)
                low[v] = min(low[v], low[w])
            elif w in on:
                low[v] = min(low[v], index[w])
        if low[v] == index[v]:
            group = []
            while True:
                w = stack.pop()
                on.discard(w)
                group.append(w)
                if w == v:
                    break
            if len(group) > 1:
                groups.append(sorted(group))

    for n in nodes:
        if n not in index:
            visit(n)
    return sorted(groups)


def reduced(nodes, edges):
    """The edges of an acyclic graph without those that follow from a
    longer way (its transitive reduction)."""
    out = {n: set() for n in nodes}
    for a, b in edges:
        out[a].add(b)
    reach = {}

    def below(v):
        if v not in reach:
            reach[v] = set()
            for w in out[v]:
                reach[v] |= {w} | below(w)
        return reach[v]

    return [
        (a, b)
        for a, b in edges
        if not any(b in below(w) for w in out[a] if w != b)
    ]


def mermaid(nodes, edges, mods):
    """A Mermaid graph; a module that is a folder gets a double border. The
    id of a node has a prefix, because a module can have the name of a
    Mermaid keyword (`graph`, `end`)."""
    lines = ["```mermaid", "graph LR"]
    for n in nodes:
        name = n[-1]
        folder = any(len(m) > len(n) and m[: len(n)] == n for m in mods)
        lines.append(f"    m_{name}[[{name}]]" if folder else f"    m_{name}[{name}]")
    for a, b in edges:
        lines.append(f"    m_{a[-1]} --> m_{b[-1]}")
    lines.append("```")
    return lines


USES = {
    "normal": "the library",
    "dev": "tests and examples",
    "build": "the build script",
    "optional": "an optional feature",
}


def workspace():
    """(name -> [(dependency, what it is used for)]) for the packages of
    the workspace; a crate used in two ways has both in one entry."""
    meta = json.loads(
        subprocess.check_output(
            ["cargo", "metadata", "--format-version", "1", "--no-deps"], cwd=ROOT
        )
    )
    deps = {}
    for pkg in meta["packages"]:
        uses = {}
        for d in pkg["dependencies"]:
            what = USES["optional" if d.get("optional") else d["kind"] or "normal"]
            if d.get("target"):
                what += f" (only for `{d['target']}`)"
            uses.setdefault(d["name"], []).append((d["kind"] is not None, what))
        deps[pkg["name"]] = [
            (name, "; ".join(w for _, w in sorted(set(ways))))
            for name, ways in sorted(uses.items())
        ]
    return deps


def crates_section(deps):
    local = sorted(deps)
    lines = [
        "## The crates",
        "",
        "An arrow reads \"uses\". The first diagram has the crates of this",
        "repository only; the tables below add the external crates.",
        "",
        "```mermaid",
        "graph TD",
    ]
    ident = {name: name.replace("-", "_") for name in local}
    for name in local:
        lines.append(f"    {ident[name]}[{name}]")
    lines.append("    mcp[netlist_mcp, Python]")
    lines.append("    mcp --> pybind")
    for name in local:
        for dep, what in deps[name]:
            if dep in ident and what.startswith(USES["normal"]):
                lines.append(f"    {ident[name]} --> {ident[dep]}")
    lines += ["```", ""]
    for name in local:
        rows = [(d, w) for d, w in deps[name] if d not in ident]
        inside = [d for d, w in deps[name] if d in ident]
        lines.append(f"### `{name}`")
        lines.append("")
        lines.append(
            "Crates of this repository: " + (", ".join(f"`{d}`" for d in inside) or "none") + "."
        )
        lines.append("")
        if rows:
            lines += ["| External crate | Used by |", "|---|---|"]
            lines += [f"| `{dep}` | {what} |" for dep, what in rows]
        else:
            lines.append("No external crate.")
        lines.append("")
    return lines


def modules_section():
    lines = [
        "## The modules of each crate",
        "",
        "An arrow reads \"uses\". A double border marks a module that is a",
        "folder; its own graph follows. Where no modules use each other in a",
        "circle, the graph leaves out an arrow that follows from a longer way",
        "(`a` uses `b` uses `c` hides `a` uses `c`), so that it shows the",
        "layers; the table under each graph has every use.",
        "",
    ]
    for crate, (src, what) in CRATES.items():
        mods, edges = crate_edges(src)
        parents = [()] + sorted(
            {m[:-1] for m in mods if len(m) > 1}, key=lambda p: (len(p), p)
        )
        for parent in parents:
            nodes, shown = view(mods, edges, parent)
            if len(nodes) < 2:
                continue
            if parent:
                lines.append(f"#### `{src}/{'/'.join(parent)}/`")
            else:
                lines.append(f"### `{crate}` (`{src}/`): {what}")
            lines.append("")
            loops = cycles(nodes, shown)
            lines += mermaid(nodes, shown if loops else reduced(nodes, shown), mods)
            lines.append("")
            if loops:
                for group in loops:
                    names = ", ".join(f"`{g[-1]}`" for g in group)
                    lines.append(f"Use each other in a circle: {names}.")
            else:
                lines.append("No circle.")
            lines.append("")
            lines += ["| Module | Uses |", "|---|---|"]
            for n in nodes:
                uses = ", ".join(f"`{b[-1]}`" for a, b in shown if a == n)
                lines.append(f"| `{n[-1]}` | {uses or '—'} |")
            lines.append("")
    return lines


def main():
    lines = [
        "# Dependencies",
        "",
        "Generated by `python3 scripts/dep_graph.py` from `cargo metadata` and",
        "from the `use` lines of the source. Do not edit it by hand: run the",
        "script again after a change of the modules or of a `Cargo.toml`",
        "(`--check` tells whether it is up to date). `docs/ARCHITECTURE.md`",
        "says what the crates and layers are for; this file shows what uses",
        "what. Test code is left out. Two kinds of use are not drawn: a call",
        "of a method that another module adds to a shared type (no `use` line",
        "shows it), and the use, by a module of a folder, of an item that the",
        "root file of that folder holds.",
        "",
    ]
    lines += crates_section(workspace())
    lines += modules_section()
    text = "\n".join(lines).rstrip() + "\n"
    if "--check" in sys.argv:
        with open(OUT, encoding="utf-8") as f:
            if f.read() != text:
                print("docs/DEPENDENCIES.md is not up to date: run scripts/dep_graph.py")
                sys.exit(1)
        return
    with open(OUT, "w", encoding="utf-8") as f:
        f.write(text)
    print(f"wrote {os.path.relpath(OUT, ROOT)}")


if __name__ == "__main__":
    main()
