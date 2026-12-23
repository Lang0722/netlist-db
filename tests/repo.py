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
    """Every netlist file that git knows in the repository."""
    listed = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, check=True)
    files = listed.stdout.decode().splitlines()
    # (src/ holds no deck, and a `.inc` file of C++ code)
    return sorted(
        f for f in files if f.lower().endswith(EXTENSIONS) and not f.startswith("src/"))


def run_dump(options, deck, folder=ROOT):
    """The lines that `spice_dump` prints for `deck`, a path in `folder`."""
    result = subprocess.run(
        [tool("spice_dump")] + options + [deck], cwd=folder, capture_output=True, timeout=120)
    text = result.stdout.decode("utf-8", errors="replace")
    if result.returncode != 0:
        text += f"<exit code {result.returncode}>\n" + result.stderr.decode("utf-8", "replace")
    return text.splitlines()


def run_stage(name, options, deck):
    """What the tool `name` of a stage after the parse prints on stdout
    for `deck`, and its exit status."""
    try:
        result = subprocess.run(
            [tool(name)] + options + [deck], cwd=ROOT, capture_output=True, timeout=300)
    except subprocess.TimeoutExpired:
        return ["<timeout>"]
    lines = result.stdout.decode("utf-8", errors="replace").splitlines()
    lines.append(f"<exit code {result.returncode}>")
    return lines
