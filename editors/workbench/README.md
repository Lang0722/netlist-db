# Circuit Workbench

An editor of our own for circuit designers: VS Code cut down to the file
editor and the plugin system, with a view that walks the hierarchy of a
netlist. It runs on CentOS 7 and later (glibc 2.17). A prototype; the name is
only a working title.

| Folder | What it holds |
|---|---|
| `cut/` | what is taken out of VS Code 1.89.1: `removed.txt`, the files and folders that go, and `cut.patch`, the edits of the files that stay |
| `circuit/` | the circuit plugin: hierarchy, schematic, source and inspector, and `engine.cc`, the program that answers its questions |
| `check/glibc.py` | fails when a program of the package needs more than glibc 2.17 |
| `build.sh` | fetches VS Code and makes the package |

The source of VS Code is not in this repository; `build.sh` fetches it.

## Build

On Ubuntu 22.04 or later, with 8 GB of memory and 8 GB of disk (CentOS 7 runs
the package, but cannot build it):

```
sudo apt install git curl cmake make pkg-config python3-venv binutils libx11-dev libxkbfile-dev
editors/workbench/build.sh
```

The package is `editors/workbench/out/circuit-workbench-linux-x64.tar.gz`. It
also holds the HSPICE plugin of `editors/vscode` with its language server.

## Install

A desktop of CentOS 7 has the libraries that it needs. A server without one gets
them with `sudo yum install gtk3 nss alsa-lib libxkbfile`. CentOS 7 keeps user
namespaces off, so the sandbox of the browser part needs a helper that runs as
root:

```
sudo tar -C /opt -xzf circuit-workbench-linux-x64.tar.gz
sudo chmod 4755 /opt/circuit-workbench/chrome-sandbox
/opt/circuit-workbench/bin/circuit-workbench /path/to/design
```

Without root, unpack it anywhere and start it with `--no-sandbox`.

Plugins come from [Open VSX](https://open-vsx.org), or from a file:
`circuit-workbench --install-extension plugin.vsix`. Microsoft's Marketplace is
only for Microsoft's own products. The editor offers the plugin interface of VS
Code 1.89: of a plugin that needs a later one, take an older release.

The editor calls no server on its own but the plugin store: for the extensions
view, and for updates of the plugins that are installed. In a closed network,
set `extensions.autoCheckUpdates` and `extensions.autoUpdate` to `false`; then
nothing is called.

## Use

The first time, the editor asks whether you trust the folder, as VS Code does. With
"No", the HSPICE plugin stays off, so the text of a netlist has no colours; the
circuit view works. A file that is opened without its folder starts in the same
way; `Manage` in the blue bar gives it trust.

Open a netlist with the button in the Circuit view, or with a right click on the
file or in its text, "Open Netlist as Circuit...". For a name that the menu does not
know, as `top.src`, take the button and choose "All files" in its window. The next
start of the editor brings the netlist back, at the same level.

A file that only defines cells, as a CDL export or a cell library does, opens at its
largest top cell, and the hierarchy starts with all the cells that no other cell
calls. A click in the Cells list goes to the first instance of the cell.

| In the schematic | |
|---|---|
| double click, or `E` on a selected instance | go into the instance |
| `B` | go back up; the instance that you leave is selected, so `E` returns |
| `F` | fit the drawing to the window |
| click | show the element in the inspector and its line in the netlist |
| `Ctrl+Shift+I` | go to an instance by its path |

Equal transistors in parallel are one symbol (`MM0 +3`, `×4`), and so are the
instances of an array (`XPAD<0:199>`). Without model cards, the name of the model
and the net of the bulk tell an NMOS from a PMOS.

The cursor on a line of the netlist selects the element in the drawing. After a
save of one of its files, the netlist is read again, and the view stays at its
place. When another program has written the netlist, the button "Read the Netlist
Again" of the Hierarchy view does the same.

In a netlist, Enter always ends the line, and Tab takes a suggestion: with the
usual setting of VS Code, Enter after `w=wn` can write another word of the file.

## The version of VS Code

1.89.1 (May 2024) is the newest one whose Electron (28) asks for no more than
glibc 2.17. Electron 29, in VS Code 1.90, asks for 2.18, and Electron 30 for
2.25. Microsoft's own download of 1.89.1 does not start on CentOS 7 either:
two of its native modules ask for glibc 2.28. `build.sh` compiles the native
modules for 2.17.

The base is frozen, so nothing has to be merged later. The other side of it:
the browser part (Chromium 120) and Node 18 get no more security fixes. Open
only files and plugins that you trust.

VS Code is under the MIT license of Microsoft, and so are the lines of it in
`cut.patch`.

## What is out, what stays

Out: accounts and login, settings sync, chat and inline chat, speech,
telemetry, experiments and surveys, the updater, the issue reporter, the
terminal, the debugger, tasks, the testing view, source control, the merge
editor, notebooks, comments, remote windows and tunnels, the browser version, the
timeline, the welcome pages, Emmet, profile export, language detection, and 71
of the 89 bundled plugins.

In: the explorer, the editor with all that language plugins add to it, search,
the extensions view, the settings and the keyboard shortcuts, the command
palette, themes, output, problems, and the plugin interface. A plugin that
calls a part that is out gets an error that says so ("This editor has no
notebooks."), and the rest of it works.

A part that is missed can come back: its files leave `removed.txt`, and its
lines in `cut.patch` go back to what VS Code has. None was brought back yet.

## Limits

- `engine.cc` is a prototype: its question belongs into the library, next to
  the other queries.
- A cell with some hundred elements is drawn, but too small to read as a whole.
  With more than 20,000 it is not drawn.
- Of a file above 50 MB the lines are shown, but the cursor on them selects
  nothing, and a save is not noticed: VS Code hands such a file to no plugin. The
  button "Read the Netlist Again" works.
- The icon is still the one of Code - OSS.
- Tried with the files of CentOS 7.5 on a Linux 3.8 kernel in an emulated
  machine, not yet on a real CentOS 7 desktop. Open VSX is set, but not tried.
