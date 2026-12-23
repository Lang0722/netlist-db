"""The repository as the test scripts see it: the tools of its build and its decks."""
import os
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

EXTENSIONS = (".sp", ".spi", ".cir", ".cdl", ".lib", ".inc", ".l", ".net", ".ckt")


# The variable names another build of the tools, such as one with sanitizers
BUILD = os.path.abspath(os.environ.get("SPICE_BUILD", os.path.join(ROOT, "build")))


def tool(name):
    """The path of a tool of the build."""
    return os.path.join(BUILD, name)


def default_decks():
    """The netlist files that git knows in the repository. The decks that HSPICE ran are packed
    in tests/hspice/: see tests/hspice.py."""
    listed = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, check=True)
    files = listed.stdout.decode().splitlines()
    # (src/ holds no deck, and a `.inc` file of C++ code)
    return sorted(
        f for f in files if f.lower().endswith(EXTENSIONS) and not f.startswith("src/"))


def run(name, options, deck, folder=ROOT, asked=()):
    """The lines that the tool `name` prints on stdout for `deck`, a path in `folder`, and a last
    one with its exit status. The lines `asked` go to its stdin."""
    try:
        done = subprocess.run([tool(name), deck, *options], cwd=folder, capture_output=True,
                              input="".join(line + "\n" for line in asked).encode(), timeout=600)
    except subprocess.TimeoutExpired:
        return ["<timeout>"]
    lines = done.stdout.decode("utf-8", errors="replace").splitlines()
    return [*lines, f"<exit code {done.returncode}>"]
