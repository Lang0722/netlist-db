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
    """[(folder, deck)]: the netlist files that git knows in the repository, each as a path in a
    folder. Of a deck NAME/deck.sp with other files, `folder` is where NAME is."""
    listed = subprocess.run(["git", "ls-files"], cwd=ROOT, capture_output=True, check=True)
    # (src/ holds no deck, and a `.inc` file of C++ code)
    files = [file for file in listed.stdout.decode().splitlines()
             if file.lower().endswith(EXTENSIONS) and not file.startswith("src/")]
    decks = []
    for file in files:
        folder, _, name = file.rpartition("/")
        if name == "deck.sp":
            above, _, name = folder.rpartition("/")
            decks.append((os.path.join(ROOT, above), f"{name}/deck.sp"))
        elif f"{folder}/deck.sp" not in files:
            decks.append((ROOT, file))
    return sorted(decks, key=lambda deck: deck[1])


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
