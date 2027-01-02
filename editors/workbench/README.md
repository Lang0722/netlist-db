# Circuit Workbench

A program for circuit designers: it shows an HSPICE, SPICE or CDL netlist as a
schematic, in a drawing of its own or as the designer has drawn it in Virtuoso,
follows a net through all levels, finds things by name and points at mistakes.
Beside the drawing is an agent: point at a block or at the whole circuit and ask
what it does. It also completes or changes the netlist, and when it is done the
schematic shows all that is different, in one go. Each change is kept, whoever
makes it, and Git keeps them. Underneath is VS Code, cut down to the file editor
and the plugin system. It runs on CentOS 7 and later (glibc 2.17). A prototype;
the name is only a working title.

| Folder | What it holds |
|---|---|
| `cut/` | what is taken out of VS Code 1.89.1: `removed.txt`, the files and folders that go, and `cut.patch`, the edits of the files that stay |
| `circuit/` | the circuit plugin. `engine/`: the program that reads a netlist and answers questions about it; the answers themselves are in the library (`src/view/`). `media/`: the page with the drawing; `schematic.js` in it makes a schematic of a level. `virtuoso.il`: what Virtuoso runs to open a schematic, to select in it, to copy how it is drawn, to change it, and to write its netlist. `sync.js`: brings the changes of a netlist into the schematics that it was written from. `history.js`: keeps each state of a netlist as a version, with Git (`versions.js`). `test/`: tests of that, with a stand-in for Virtuoso. `example/`: the netlist behind "Try the example", and what a simulation of it gives |
| `agent/` | the agent plugin. `harness/`: the agent itself, a program in Go that asks the model, runs the tools and keeps the conversations; `vendor/` in it has the source of the modules that it uses. `media/`: its page, a small terminal in which the program of [cli-tui](https://github.com/Lang0722/cli-tui) draws the conversation. `tools.js`: what the agent can ask about the circuit that is open. What it can ask about any netlist is defined in the library (`src/agent/`, [`docs/TOOLS.md`](../../docs/TOOLS.md)). `edits.js`: what the terminal shows of its edits, a line for each, and all that is different when it is done. `proposed.js`: a change that it asks about, in the drawing and in the text, until you have said yes or no. `skills/`: how it does a kind of work, such as to prove in a simulator what it says of a circuit |
| `picture-viewer/` | a small plugin that shows a picture in a tab, such as a plot that the agent has made. VS Code's own can also play sound and video, and is out |
| `make/` | the steps of the build: `patch.js` applies `cut.patch`, `compile.sh` compiles C and C++ for glibc 2.17, `editor.js` compiles VS Code and puts the program together, `glibc.js` fails when a part of it needs more than glibc 2.17. `zig.patch` is a correction of the compiler, which `vendor.sh` applies |
| `build.sh` | makes the package, without network |
| `test.sh` | builds what the tests need, and runs them ("Tests", below) |
| `vendor.sh` | fetches what the program is made of, for another version of it |

In the plugins for the circuit and the agent, `extension.js` only puts the parts together. Its first
comment lists them.

The source of VS Code, Electron, the compiler and all else that the build needs is in
[`third_party/workbench`](../../third_party/workbench/README.md).

## Build

On an x86_64 Linux, CentOS 7 or later, with 6 GB of memory and 3 GB of disk:

```
editors/workbench/build.sh
```

It needs no network, and nothing but bash, tar, gzip and xz: the compilers and Node come
with this repository, and it takes no notice of what the setup of other tools has put
into your shell. The package is
`editors/workbench/out/circuit-workbench-linux-x64.tar.gz`. It also holds the HSPICE
plugin of `editors/vscode` with its language server. To try the program without
unpacking that, start `out/latest/program/circuit-workbench/bin/circuit-workbench`.

The first build takes some minutes, the next one does only what has changed: after a
change in `circuit/` or `agent/` it takes seconds. What earlier builds made stays in
`out/`; delete that folder when it gets too large. When the repository is on a network
drive, let the build work on a local disk: `editors/workbench/build.sh /tmp/workbench`.
Of the plugins, the package has the files that git knows, so a new one counts after
`git add`. Any other file could be private: the build names it, and leaves it out.

## Tests

```
editors/workbench/test.sh
```

builds the engine and the programs of the agent with the compilers of this computer, into `build/`
of the repository, and runs the tests of the window, of the agent and of its programs. That takes a
few minutes, and no package. It needs CMake with a C++ compiler, Go 1.27, Node 22 and git. The first
lines of the script name its parts, to run one alone: `editors/workbench/test.sh window`. GitHub runs
them for each pull request.

The tests need neither a screen nor a model: a stand-in for VS Code runs both plugins, and one
for the server (`agent/test/model.js`) gives the answers of the test. Where `hspice` is in the
`PATH`, `verify.test.js` also runs the test benches of the skill, and looks at what comes out.

To test the programs of a package, name them:

```
out=$(realpath editors/workbench/out/latest)
CIRCUIT_ENGINE=$out/engine/circuit-engine CIRCUIT_GIT=$out/history/git \
  CIRCUIT_AGENT=$out/agent/circuit-agent AGENTTUI=$out/agent/agenttui \
  SRP_MCP=$out/results/srp-mcp editors/workbench/test.sh window agent
```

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
nothing is called. The agent calls its model when you ask it something, see
[below](#the-agent).

## Use

The program starts with a page that opens a netlist: with the button, from the list of
the netlists in the folder, or from those that were open before. "Try the example"
opens a small voltage regulator with two mistakes in it, to look around.
`circuit-workbench top.sp` goes straight to the drawing, and a second netlist gets a
window of its own. `circuit-workbench -g top.sp:5000` shows the text as well, at this line, and
its place in the drawing. The next start brings back the netlists of the last session, at the
same level.

In Virtuoso, the button "HSPICE Netlist" in the window of a schematic writes its netlist and
opens it here; more on that below. File → Export → CDL in the main window of Virtuoso, and ADE
with the simulator hspiceD, write a netlist for this program as well. Netlists for Spectre are
not read: the program says so when you open one, as it does for other files that it cannot read.

On the left are the blocks of the netlist, one inside the other, and its cells ("Hierarchy"), or in
their place the versions of the netlist ("[History](#use)"). In the
middle is the drawing of one level. A click on a thing says in one line what it is, on the lower
edge of the drawing; "All properties" there, or `Q`, opens the panel on the right with all of it, and
it stays open until you close it. Above the drawing are the way to this level, the search, and the
buttons for what you do with the circuit. What is rarely needed is behind the button with the
three dots: another netlist, the history, a picture, the help. On the drawing itself is a strip
with what is shown, and how large. A dot at "Ask" says that the agent waits for your answer. All commands are in the menu "Circuit", too; a right click on a
thing offers what can be done with it. `?` explains the symbols and the keys. In a narrow window the
buttons are only pictures: the tip says the name.

The files of the folder, the search in them, and these lists ("Blocks and Cells", "History") are in the menu "View", and so is "Appearance", which
brings back the bar with icons on the left ("Activity Bar Position") and the line at the bottom of the
window ("Status Bar"). The schematic and its netlist have no tabs while nothing else is open beside them.

| In the drawing | |
|---|---|
| click | show what it is; a net stays lit in every level that you open |
| `Ctrl+click` | select one more, or one less: devices, blocks and nets |
| `Shift+drag` | select all that is in a box |
| double click, or `E` | go into the block |
| `B`, or `Ctrl+E` | go up one level; the block that you leave is selected, so `E` returns |
| double click on a pin of the cell | go up to the net that it is connected to |
| `Alt+Left`, `Alt+Right` | back, forward |
| wheel, drag, right drag | zoom, move, zoom into a box |
| the arrow keys | move the window over the drawing, as long as you hold one |
| `Shift+wheel`, or two fingers to the side | move to the left and to the right |
| `]`, `[` or `Shift+Z` | twice as large, half as large |
| `Z` | zoom into a box: draw it with the left button, or click on two of its corners |
| `F` | fit the drawing into the window |
| `O` | draw only what is selected, and once more the whole schematic |
| `Ctrl+F` | find |
| `Ctrl+C` | copy the paths of what is selected, one in each line |
| `Q` | show or hide the panel on the right |
| `V` | show what is selected in Virtuoso, see below |
| `C` | draw the schematic as it is in Virtuoso, and in this program's own way again, see below |
| `N`, `P` | go to the next place that has changed, and to the one before, see below |
| `X` | show the circuit as it was before the change, and as it is now again |
| `Esc` | clear the selection, then the nets that are lit; with `Z`, give up the box |

The drawing glides from one state to the next, into a block and out of it, to what you looked
for and to what has changed, so that you do not lose your place. Where the desktop asks for less
motion, or with `workbench.reduceMotion` set to `on`, it goes there at once.

The wheel zooms at the place of the mouse, with `Ctrl` as well as without it. On a touchpad two
fingers zoom when they go up and down, or apart, and move the drawing when they go to the side. In
the search, the table, the lists, the panel and the text the keys do what they always do there: the
arrow keys move the drawing when none of these has the keyboard.

**A part of a large schematic.** To understand how a few devices in it work together, select
them: one after the other with `Ctrl+click`, or with a box. Nets can be selected as well. The
panel on the right lists the devices with their sizes, and says how they are connected: which
nets are only between them, which lead to the rest of the circuit and to what there, and which
are supplies. `O` draws them alone, and each one stands as in the whole schematic. A dashed pin
leads to the rest: a double click on it draws what is there, too, "Add neighbours" does so for
all of these pins, and `Del` takes out what is selected. `O` once more, or `Alt+Left`, goes back
to the whole. `Ctrl+F9` asks the [agent](#the-agent) how the part works.

A level with more than 10,000 elements is not drawn as a whole, unless you want it as it is in
Virtuoso, and it has no more than 10,000 symbols there. What you select in it is drawn: from the
search, the table of devices, the text, or from Virtuoso. So you begin with one device and add its
neighbours.

**From the text to the schematic.** Open a netlist as a text and put the cursor anywhere in a
subcircuit: `F9` shows its schematic, with the device of the line selected. On the line of a
block (`X…`) it shows what is in that block, and `Shift+F9` shows the net under the cursor. With
several lines selected, `F9` shows the devices of all of them. The line above each `.subckt` says
"Show schematic" and how often the cell is used, a right click does
the same, and the tip at the name of a cell has a small picture of its schematic. It works in
included files too, and for cells that nothing uses: the list "Cells" on the left has them under
"Not used".

| In the text | |
|---|---|
| `F9` | show the schematic of the cell, or of the block on the line, or the devices of all lines that are selected |
| `Shift+F9` | show the net under the cursor |
| `F12`, `Shift+F12` | go to the definition of a cell, list where it is used |

**The real schematic, in Virtuoso.** The button "Virtuoso", or `V`, opens the schematic that this
level was written from, selects all devices and nets there that are selected here, and zooms to
them. With a right click on a block, the schematic of its cell opens; a right click in the text
of the netlist shows the device or the net under the cursor, or the devices of all lines that are
selected. For this, schematics are opened for reading only, and nothing in them is changed. The
first click asks before it sends anything.

**And back from Virtuoso.** Select symbols, pins and wires there, one or many, and right-click on
one of them: the menu has the entry "Show in Circuit Workbench". This window comes to the front
and has the same devices and nets selected, in the instance to which you have gone down in
Virtuoso. They are lit in the drawing, and marked in the text of the netlist, which opens below
the drawing for that. (Once you have closed the text, it stays closed until you press "Netlist".)
`O` then draws them alone. The symbol of a supply, such as `vdd`, counts as its net. When several
windows are open, the one that you used last answers if its netlist has that schematic, and
otherwise another one that has it. If a right click does not select the symbol in your version of
Virtuoso, click on it first. The other way to ask is a right click on the empty drawing here:
"Show here what is selected in Virtuoso".

**The schematic as the designer has drawn it.** A netlist does not say where things stand, so this
program chooses the places itself. One click on "As in Virtuoso", or `C`, copies the schematic from
there instead: each symbol with its own lines and texts, turned and mirrored as it is, each wire on
its way, the pins, the names of the wires, and what the designer has written and drawn beside them.
It stays like this for each level that you open, until you press `C` again. All else works as in the
other drawing: select, follow a net, go into a block, the checks, the comparison, the operating
point, the pictures. Virtuoso only reads for this. No window opens there, and nothing is selected or
changed.

The connections and the values are still those of the netlist, as that is what is simulated. The
line in the corner of the drawing says which schematic it is, and whether something is not the same
in the two. A click on it lists that, and leads to each place:

| | |
|---|---|
| a pin on another net | has a yellow ring, and the net of the netlist beside it |
| another value | that of the netlist is drawn, and the tip at the device has the one of the schematic |
| an element that only the schematic has | is dim and dashed. It can be one that the netlister leaves out |
| an element that only the netlist has | stands in a dotted frame, near to what it is connected with, and its dashed wires have the names of its nets. This program has chosen that place |

A copy is kept on this computer. So the schematic is there at once the next time, without Virtuoso
as well, and also a level with thousands of devices takes less than a second. When you open a level,
or come back to this window, Virtuoso is asked whether the schematic is still the same. If it is
not, you see the new one. Only two things are still drawn in this program's own way: a part of a
level (`O`), and a comparison in which more than 40 elements of the level are new or gone. Virtuoso
has to be connected for a new copy, see below; the first time, the program asks before it sends
anything.

**The netlist, with a button in Virtuoso.** The window of a schematic there has the button
"HSPICE Netlist" in its toolbar. hspiceD writes the netlist of the design in that window, and it
opens here: at the schematic that is in front there, with what is selected in it. ADE does not
have to be open. After a change of the schematic, press the button again: the new netlist takes
the place of the one before, in the same window. When this program is not running, Virtuoso
starts it. The menu of a right click beside all devices has the button as well.

| | |
|---|---|
| Which design it is | the one with which the window was opened, also when you have gone down into a block of it |
| Schematics that are not saved | hspiceD takes only schematics that are checked and saved. If the design has some that are open with changes, Virtuoso asks whether to check and save them. When the check finds errors, it says so and writes no netlist |
| Design variables | those of ADE, if it is open for this design, or else those that are stored with the cell |
| Models, analyses, corners | are not in it: ADE adds them for a simulation. "Checks" can take the models from another file, see below |
| Where the netlist is | `~/simulation/circuit-workbench/LIBRARY/CELL.sp`, or beside the simulations of ADE if they are elsewhere. The netlists of ADE itself are left alone |
| When it was changed here | it stays, and the new one is `CELL-1.sp`. "Bring them over" puts your changes into that one, see below. (A netlist whose changes are all in the schematic, with "Update Virtuoso …", is replaced: nothing is lost with it) |

**How Virtuoso gets the button and the entry.** Circuit → "Connect to Virtuoso", which is on the
first page of the program too, does it or says what is missing. From then on each Virtuoso gets
both when this program sees it for the first time, and a line in its main window (the CIW) says
so. The dot on the button "Virtuoso" is green when Virtuoso is there, and yellow when it does not
answer, as while a dialog is open in it.

This goes through [virtuoso-bridge-lite](https://github.com/Arcadia-1/virtuoso-bridge-lite),
version 1.1 or later (`virtuoso-bridge status` says which one it is). Type
`virtuoso-bridge start`, on the machine of Virtuoso or on another computer that reaches it over
ssh, and paste the line that it prints, `load("…")`, into the main window of Virtuoso. The
program finds the bridge by itself when both run on the same machine and for the same user, and
also when the bridge on this machine leads to Virtuoso on another one (`VB_REMOTE_HOST`).

**Virtuoso on another machine.** Circuit → "Connect to Virtuoso on Another Machine..." asks where
the bridge is: the IP address or the name of that machine, a colon, and the port, as in
`10.1.2.3:65432`. Both stand in the main window of Virtuoso, in the menu RAMIC → "RAMIC
Bridge...". Write `me@ws7:65432` if you have another user name there. The address is kept
(`circuit.virtuosoAddress` in the settings), and the program connects to it each time it starts.
It takes the way that works:

| | |
|---|---|
| Directly | At first the bridge takes connections only from its own machine. To change that, switch off "Local connect only (127.0.0.1)" in the same window of Virtuoso and press "Apply changes". Look at the port again then: it can be another one. What goes over the network then is signed, but not encrypted |
| Over ssh | nothing has to be changed in Virtuoso, but `ssh ws7` has to work without a question: with a key, or over a connection that you have open already (`ControlMaster`). A key with a password that GNOME Keyring has not opened yet waits until you click: the start of the program asks for none |

The bridge takes only its own user. It knows you by a key, the file
`~/.virtuoso-bridge/bridge_token` over there. The program finds it if both machines have the same
home, and brings it if ssh works. If not, it asks for it once, and [keeps it](#where-keys-are-kept).
When it does not get there, it says why and what helps. If the files of the bridge name another
machine than your address, as after a new start in a compute farm, one click goes to that one. A
tunnel that you have made yourself works as well: `localhost:PORT`.

When the line to that machine breaks, the program opens another one. A change of a schematic that
was on its way then is not made twice: the list "Update Virtuoso" looks at the schematic again,
and shows what has become of it.

A Virtuoso on another machine cannot call this program. So click into the window here after you
have chosen the entry or the button there.

The button and the entry work without the bridge, too: "Connect to Virtuoso" gives you a line for
that. Paste it into the CIW, or put it at the end of your `.cdsinit`: then each Virtuoso has both
from its start. Without the bridge, the way from here to a schematic is a line to paste into the
CIW each time. If you want a key for the button, too, add one after that line in `.cdsinit`:

```
hiSetBindKey("Schematics" "Ctrl<Key>F9" "CwbNetlist()")
```

Which schematic it is, the netlist has to say: hspiceD and the CDL export write the library,
the cell and the view above each cell. When Virtuoso does not have that library, the program
offers the others that have the cell.

**What you change here goes into that schematic, too.** A change is made in the netlist, by you or
by the agent, and the next netlist from ADE would be without it. So a line in the corner of the
drawing counts what the schematics do not have yet: "3 changes are not in Virtuoso yet". The button
"Update Virtuoso …" there, or Circuit → "Update the Schematic in Virtuoso...", opens the list of
them on the right, for each schematic and in the words of the circuit, `M7`: W 4u → 8u. The program
compares it with the schematics as they are now, and does so again each time you come back from
Virtuoso. This changes nothing there.

| | |
|---|---|
| "Update the schematic" | puts in what is ticked. You see it in Virtuoso at once, checked, selected and not saved |
| "Check and save" | does then what the button of that name in Virtuoso does; with an error it is not saved |
| "Discard edits" | brings back the schematic as it was saved the last time, as the entry of that name in Virtuoso does |
| "Update and save" | does the first two in one step |

| Change in the netlist | In the schematic |
|---|---|
| a value | goes into the form of the device, written as the old one is (`4u`, `wn*2`), and the kit works out the rest, as if you had typed it there |
| another model or cell | the device gets its symbol, in the same place, if the pins of the two stand alike |
| a pin on another net | the wire that only this pin had goes, and a short wire with the name of the net comes |
| a new device | stands in a free place near what it is connected to, with a name at each pin and its values as the netlist writes them, formulas too |
| a device less | it goes, with the wires that only it had |
| another name of a device | the device gets it, also when another one had it before: `M9` is gone, and `M8` is `M9` now |
| another name of a net | nothing: the net keeps the name that it has there. A new net whose name the schematic has for another one gets a free one, such as `net1_2`, and the list says so |

By hand stay new cells and the pins that a cell gets or loses, which need a schematic and a symbol
first, a `.global` net whose name does not end with `!`, a value or a waveform that the form of a
new device has no field for, and what is from ADE: analyses, options, parameters. The list has them
as well, and says of every other change that cannot be made from here why not. Once a symbol has its
new pin, look again, and the update connects it where the cell is used. Only the circuit
goes there. Where things stand in the drawing here does not: in Virtuoso your own drawing stays,
and only what is in the list changes.

Nothing is written over that somebody else has done, unless you say so. What was changed in the
schematic since the netlist was written is left alone, and the list shows both: tick it, or click
on "Write over it", if the schematic is to get what you have. A schematic that is open for editing
elsewhere, that you may not write, or that has changes of yours that are not saved, is not touched,
and the list says who has it open. If one step of an update fails, all of it is taken back. If
Virtuoso or its bridge goes away meanwhile, the list says what helps, and goes on by itself when
Virtuoso is there again.

**When Virtuoso writes the netlist anew before that.** ADE writes over its netlist with each
simulation, and the new one is without what the schematic did not have yet. Then the corner says "2
changes made here are not in this new netlist". "Bring them over" puts them in, and they are on the
list for the schematic again. What was changed in Virtuoso stays as it is there. If it is the same
value that you have changed, yours is not brought over, and the program says which one that is. Both
sides can be right, and not fit together: you have put a resistor before a gate, and that transistor is
gone in Virtuoso. What is open or wrong then is on the list before you bring anything over. "Leave
them out" is for changes that nobody wants any more. "Take it back", above the drawing, goes back to
the netlist from before, and its changes are on the list as they were.

To know what is new, the program keeps a copy of each netlist that Virtuoso has just written, when
it is opened here. If one was changed before that, "Choose the netlist as Virtuoso wrote it …" at the
end of the list takes another file for the comparison. "Forget these changes …" is for a schematic
that has them already.

The way from here to a schematic is in use with a real Virtuoso. The way back, the copy of a
schematic, the button, the update and the address of another machine have so far been tried with the
programs of the bridge, with a real ssh and with a stand-in for Virtuoso that runs the same SKILL,
not with Virtuoso itself. Let the first update go into a copy of a cell.

**Follow a net.** Click a wire. The panel lists every device pin on that net in all
levels: drains, sources and supplies first, then gates, resistors and capacitors, bulks.
A click on one goes there. A right click copies the full name of the net, also as
`v(xldo.vgate)` for a waveform viewer.

`Ctrl+click` follows one net more, or one less, in whichever level you are. Each of several has a
colour of its own: in the drawing, in the label above it that names them, and where the panel lists
it. It keeps the colour in every level, and in a picture. There are four colours, chosen so that they
can be told apart without seeing red or green as well; the fifth net begins again with the first one,
and its lines are broken. On a bus the colours of its nets follow each other. A click on a name in the
label shows where that net is, or goes to the level where you chose it. A click on a net that is lit
already tells about it in the panel, and the others stay; a click on any other net follows that one
alone. `Esc`, or the cross in the label, ends it.

**Find.** A part of a name is enough, and `*` and `?` stand for any letters. Paths may
look as other tools write them: `X1.X2.M3`, `/I1/I2/M3`, `v(x1.out)`; levels of a test
bench in front of them do no harm.

**Checks.** The red and yellow marks in the drawing, and the list behind the button:
files, cells and models that are missing, wrong numbers of pins, open gates, inputs and
bulks, nets that nothing drives, bulks on the wrong supply, and current mirrors and
differential pairs that do not match. A click goes to the
place. It is a first look, and does not replace LVS or ERC. When the netlist lacks cells,
models or parameters that are in another file, choose that file there: it is read too, and
what it has beyond that is left out. The netlist itself stays as it is.

**Current mirrors and differential pairs.** Click a transistor of one: the others are
framed in the drawing, and the panel lists all of them with their sizes and how many times
as wide they are, `1 : 4`. Without a selection it lists the mirrors and pairs of the level.
Two lengths or two models in a mirror, or a pair whose halves are not alike, are among the
checks.

**Sizes.** The button "Devices" shows the devices of the level in a table, or those of all
levels below it: width or fins, length, fingers, how many in parallel, value, nets. The field
above it takes a part of a name and conditions, `pch l<40n m>=2 net=vout`; a click goes to
the device. Of a level that has only blocks, the table shows the devices of all levels below at
once. The table can be copied for a spreadsheet or saved as CSV. Without a selection,
the panel says what a block is made of, by model, and at the top level what is simulated:
analyses, temperature, corners, parameters, measures.

**The operating point of a simulation.** When HSPICE has simulated the netlist with `.op`, the
drawing shows what came out: the voltage of each net, and at each transistor its current and whether
it is in saturation, linear or off. Each block says what it takes from its supplies, as does the tip
in the list on the left. The listing, `ldo.lis` beside `ldo.sp`, is found on its own, and read again
after the next simulation; the button "Op point" asks for one that lies elsewhere, or hides the
values. The line at the top of the drawing chooses the point, if there are several (temperature,
sweep, corner, time), and what stands at the transistors: current, Vgs, Vds, margin to saturation,
gm, gm/Id. The tips and the panel have all values, and so has the table of devices, where the field
takes `region=linear`, `margin<50m` or `gm/id>15`. The checks list the mirrors and pairs that are
not in saturation, and the bulks that conduct.

**What has changed, at the symbols.** When the agent is done, when Virtuoso has written a new
netlist, or when another program has changed it, the drawing shows what is different in the circuit.
`W 4 → 6 µm` stands beside the transistor, a pin that is on another net has a ring and the names of
both nets, what is new has a green ground, and a block says how many changes are inside of it. The
line above the drawing says who it was, when, and why. It stays until you press "OK", also when you
were away meanwhile. In a schematic that is copied from Virtuoso all stays where the designer has
put it: what is new gets a free place there, and what is gone is dim. The line in the corner says
then that the schematic in Virtuoso is without these changes.

| | |
|---|---|
| `‹ 1 of 6 ›`, or `N` and `P` | go from one change to the next, also into other cells |
| `3 changes →` at the edge of the drawing | so much of it lies outside of the window, on this side. A click goes to the nearest one. The drawing never goes there by itself |
| "Before" and "Now", or `X` | the level as it was, with what is gone in red, and as it is. Both have the same arrangement, so only what is different moves |
| the tab "Changes" | lists all of it, cell by cell, and the reasons that the agent gave. A click on one goes there, and the arrow beside it takes only this one back |
| "Text" | the two texts, side by side |
| "Take it back", "Take all back" | the netlist is as it was before |

All that the agent changes for one question is shown in one go, however many edits it takes. Until
it is done, the line only says that it is at work, and counts them. What another program changes
with pauses of less than ten minutes belongs together, too. What you change by hand you know of: it
is in the history, but nothing points at it.

**The history.** Each state of the netlist that this program sees is a version by itself, whoever
made it: the agent, you, Virtuoso, or another program. What has changed while it was not open here
is seen when you open it again. "History", beside "Hierarchy" at the top of the left column, lists
the versions as Git lists its commits, the newest first: why, who it was, when, in which cells, and
how many devices are different (`~`), new (`+`) and gone (`−`). "Now" is the netlist as it is, and
"Virtuoso" the last one that Virtuoso has written. All that the agent has done for one question is
one entry, and its edits are a branch of it, which is there when you click on it. Below the list
stands what the version in front has changed, cell by cell, as the files of a commit.

| | |
|---|---|
| a click on a version, or `↑` and `↓` | draws the circuit as it was then, with what was different from the version before. If the netlist is open below the drawing, it shows the two texts side by side |
| a click on a device below the list | goes to it in the drawing, also in another cell |
| "Only ldo" | lists only the versions that have changed the cell that is open |
| "Its changes" and "Against now", above the drawing | what this version has changed, or all that has changed since then |
| "Go back to it" | the netlist is as it was then. That is a new version, so nothing is lost with it |
| "Give it a name …" | such as "Tape-out" |
| `✕` | the netlist as it is now |
| "What has happened to it" | the history of one device, in its properties: `W 4 → 6 µm`, when, by whom and why |

[Git](https://git-scm.com) keeps the versions. It comes with the program, as CentOS 7 has an old one
or none. Each version is a commit: its author is who made the change, its message says why, a note
to it says what is different in the circuit, and a name is a tag. So all that Git can do works with
it. The path of the repository stands below the list while no version is in front, with a button to
copy it:

```
git --git-dir PATH log -p                         # who has changed what, when and why
git --git-dir PATH diff Tape-out main -- ldo.sp   # from the version with this name to now
git clone PATH                                    # all of it, in a folder of your own
```

Nothing is written beside your netlists: Virtuoso deletes the folders into which it writes, and a
repository that you have there stays as it is. Those of this program are in its own folder, one for
each folder that has netlists. Kept are the netlist, and of the files that it includes those that a
designer changes: all in its folder, all with cells of the circuit, and small ones that you may
write. The models of a process are not. A version of a netlist with 115 MB takes a second. Git packs
them from time to time: eight of that one took 200 MB before, and 24 MB after it.

The setting `circuit.historyFolder` names another place, such as a disk with more room or with a
backup, `circuit.git` another program git, and `circuit.history` switches all of it off.

**Compare two versions.** Circuit → "Compare with Another Version..." asks for the other netlist,
and shows what is different in the same way: at the symbols, and in the tab "Changes". Compared is
the circuit: sizes, models, connections, new and missing devices. Other names of devices and nets,
another order of the lines and other ways to write a number are no difference.

**The text.** The button "Netlist" shows the text below the drawing. The one beside it puts the
text at the side of the drawing, and back; the program remembers that, and how large the text is
in each of the two places. A dot at "Netlist" says that there are edits which are not saved. A
click in the drawing goes to the line, and the cursor on a line selects the element in the
drawing. With several devices and nets selected, the lines of all of them are marked, and the
names of the nets in the cell; several lines that you select there are selected in the drawing.
Change a value and save: the drawing follows, and the view stays at its place. The same happens
when another program writes the netlist anew. In a netlist, Enter always ends the line, and Tab
takes a suggestion: with the usual setting of VS Code, Enter after `w=wn` can write another word
of the file.

**Very large netlists.** One with a million lines and 160 MB is drawn some 10 seconds after you
open it, and its text is there 3 seconds after "Netlist", at the line that you have clicked. The
text has all that a small one has: tips, suggestions, "Show schematic" above a cell, marks at
mistakes, and typing is as quick. Only a few seconds later, when all of it is read, the tips say
everything. The program needs 2.5 GB of memory for the drawing of such a netlist, 4.5 GB with its
text, 6 GB while you type in it, and 10 GB for some seconds when the agent changes it.

**The font** of the text, and of the terminal of the agent, is JetBrains Mono. It comes with the
program, so nothing has to be installed. For another font or size, in both, set
`editor.fontFamily` and `editor.fontSize`.

**Pictures, and all schematics in one file.** "Picture of the drawing", behind the three dots,
copies the drawing or saves it as PNG or SVG, dark on white. "All schematics in one file" makes a
page of HTML with each cell of a block or of the whole netlist: its schematic, the sizes of its
devices, the operating point if it is shown, and what is different when two versions are compared.
It needs nothing else: any browser shows it, prints it and makes a PDF of it, and a click on a block
goes to its schematic. With "As in Virtuoso" on, the schematics in it are drawn as they are there,
too. What was never copied is copied for it, if Virtuoso answers.

A file that only defines cells, as a CDL export or a cell library does, opens at its
largest top cell, and the list on the left starts with all the cells that no other cell
calls.

Both plugins, the circuit and the agent, also run in an unmodified VS Code; only the menu
"Circuit" is missing there, and its commands are in the command palette. The page of the
agent is at the bottom there: "View: Move Panel Right" gives it more height. The colors, the hidden
bars and the tabs that come only when they are needed are also of this program alone.

## The agent

The button "Ask", or Circuit → "Show the Agent", opens the agent to the right of the drawing, in a
small terminal. In a small window the lists on the left make room for it, and come back when you
close it. Its page is the one of [cli-tui](https://github.com/Lang0722/cli-tui). Ask there in your
own words what a block does, why a check stands there, or which transistors are not in saturation.
The agent does not have to guess from the text: it can ask the program for the circuit, with its
levels, nets and calculated sizes, for the checks, the operating point, for what is different in
another version, and for what has happened to the netlist or to one device. It has [twelve
tools](agent/HANDOVER-cli-tui-backend.md#3-give-it-the-tools-for-the-circuit) for that, and each
answer is short enough for a model, however large the netlist is.

It also knows what you have selected, so "what is this for?" is a whole question. The line above
the terminal shows what that is. With several devices and nets selected, it gets all of them,
with their sizes and what is between them and the rest: `Ctrl+F9` then explains how this part of
the circuit works. The other way round, it can select a part of a schematic for you, or draw it
alone, to show what it writes about.

| | |
|---|---|
| `Enter`, `Shift+Enter`, `Esc` | send, another line, stop the agent |
| `/` and `?` | its commands, `/model`, `/approvals` and `/compact` for example, and all its keys |
| `Ctrl+I` in the drawing or in the text | puts the name of what is selected there into the message. So does a right click → "Ask the Agent About This", also in the lists on the left |
| the mouse on a name in an answer | lights it up in the drawing |
| a click on it | goes there, at `ldo.sp:67` to the line in the text, and at the name of a file, such as a testbench or a plot, to that. A short name such as `mm1` means the one of the cell that the answer is about: the tip at the name tells where it goes |
| `y`, `Esc` | make the change that it asks about, or refuse it. After `Esc`, say what it should do instead |

**It proves what it says.** The netlist is the code, and the simulator is its compiler and its
test. When you ask what a block does, the agent reads it, and then runs HSPICE, FineSim or
PrimeSim on it before it explains anything: a circuit can look right in a netlist and still not
work. It writes the block and a small testbench into the folder `verify`, with the claims that its
explanation stands on as measurements. The answer has the simulated numbers in it, and ends with
what was verified and what was not. You are asked for the testbench and for the command; with "don't
ask again for commands that start with `hspice`" the second question is gone. Where no simulator
can run, or when you let the agent only look, it explains the circuit from reading, and says so.

It finds the simulator if you can start it in the shell from which you start this program, or
through the scripts in the folder. If your place needs more (a module, a queue, a library of
models), it asks once, and can keep the answer in the file `AGENTS.md` of the folder.

**It reads the results of simulations**: the waves of HSPICE (`.tr0`, `.ac0`, `.sw0`), its
measurements (`.mt0`, `.ma0`, `.ms0`), and the `.raw` files of other simulators, however large they
are. It knows which ones lie beside the netlist, and says so when they are older than the netlist.
"Plot the output and the gate for the first 20 ns" opens a picture below the schematic. This is
[SPICEResultParser](https://github.com/Lang0722/SPICEResultParser), which comes with the program,
with a Python of its own. Waves in the format FSDB it can read only through WaveView.

You can write on while the agent works: it hears that at its next step. The buttons above the
terminal begin a new conversation, or open an earlier one.

**When it is done, you see all that it has changed, in one go.** While the agent works, the drawing
stays as it is. The line above it counts the changes, and the terminal has a short line for each,
with the reason. Then the drawing shows what is different from before your question, see
[above](#use), and the terminal the lines of each file, and what that is in the circuit:

```
• In the circuit:
  ldo: CFF C 2 → 3 pF
  error_amp: MN0 W 4 → 6 µm
  error_amp: MPD2 Gate pd_n → pdb
```

What a command of it changes, as `sed` or a script does, counts like its edits. Each of them is a
version by itself in the history, with its reason and your question. So you can let the agent work
on its own and look at the result: you can take back one change of it, all of them, or go back to
any step between.

**What it may do on its own** you choose with `/approvals`, or with the setting `agent.approval`:

| | |
|---|---|
| "Only look" | it changes no file and runs no command |
| "Ask before changes" | it asks before each change and each command. So it is until you choose otherwise |
| "Change files without asking" | it changes the files in the folder at once, but for hidden ones, and asks before each command |

Whatever you choose, it asks before it reads a file that is neither in the folder nor open here. The
answer to a question can also be that it need not ask again, for these files or for commands that
begin alike.

When it asks about a change of the netlist, the drawing glides to what the circuit would be:
"Before" and "After" show it both ways, with the same marks at the symbols. Below the drawing, the
new text stands side by side with the old one. What you have selected stays selected. Answer in the
terminal, or with "Apply" and "Don't apply" above the drawing. Where the operating point is shown,
its values stay those of the last simulation, and a line says so. What is changed is the netlist;
"Update Virtuoso …" brings it into the schematic there, see [above](#use).

A new netlist is drawn in the same way before it is saved, and opened when the agent is done. If
the agent need not ask, you see it at the end, too: with all that it has changed in it on the way,
in one go. The name of your own netlist, above the drawing on the left, leads back to that.

Your own netlist stays open when the new one is a testbench for it: that is only drawn while you are
asked for it, and its name in the answer leads to its text. It also stays when the agent, without
asking, has changed it as well as written a new one: then you see what is different in it.

| | |
|---|---|
| `Ctrl+F9`, or a right click | explain what is selected: a device, a net, a block, several of them as a part of the circuit, a cell, lines of the text |
| Circuit → "Go Through the Checks" | what is a mistake, what is intended, and how to correct it |
| Circuit → "Write a Test Bench" | a netlist of its own for the selected cell, with supplies, inputs, loads, analyses and measures, which runs before you get it if there is a simulator |
| Circuit → "Write Here with the Agent" | say what is missing at the cursor in the text, and the agent writes it |
| the light bulb at a mistake in the text | ask the agent about it |
| `Alt+\` in the text | complete the netlist at the cursor. `Tab` takes what it proposes, `Esc` drops it |

After a change, the agent hears which checks are new and which are gone. In the text you can undo it
like your own typing, and what you have not saved stays unsaved. A command of the agent that needs
the password of a server, as `git` and `ssh` do, fails and says so: no window of the system asks for
it.

**The first time.** The agent has to know where its model is. "Connect a model" on its page, or
"Connect a Model..." in the menu of the page, asks for the address of the server, for example
`http://server:8000/v1`, and for the key if the server wants one. Then you choose among the
models that it has. The program [keeps the key](#where-keys-are-kept), and gives it to no other
server than this one. Or start the program with `OPENAI_BASE_URL` and `OPENAI_API_KEY` set.

Any server will do that speaks the API that OpenAI began ("chat completions"), as vLLM, SGLang,
Ollama and most gateways do. The model has to be one that can use tools, and some servers want to
be told so: vLLM needs `--enable-auto-tool-choice` and the `--tool-call-parser` of the model,
SGLang the latter. Ollama forgets the beginning of a long conversation unless you give it more
room, with `OLLAMA_CONTEXT_LENGTH`.

`agent.model` names the model; without it, the first one of the server answers. `agent.effort`
says how long it thinks. `/model` in the conversation changes both for this one.

If the computer reaches the server only through a proxy, name it in the setting `http.proxy`, or
start the program with `HTTPS_PROXY` or `HTTP_PROXY` set. Servers in your own network that are
reached without it go into `NO_PROXY`.

**What leaves the computer.** Nothing of your netlists before you ask the agent something, or
press `Alt+\`: until then the server is only asked for its models. Then the model gets your
question and what the agent reads to answer it: the place that you have open, parts of the
netlist, lists of devices, results of a simulation, files. For `Alt+\` it is the cell around the
cursor, with the names of the cells, models and parameters; with `agent.complete` set to
`typing`, that goes out whenever you pause at the end of a line. All of it goes to the server
that you have connected (`agent.baseUrl`), and to no other. If it is not one of your own, ask
whether your netlists, and what a foundry gave you, may go there. The conversations are kept in
`~/.local/share/circuit-agent/sessions`. If you want no agent, disable "Circuit Agent" in the
extensions view, where `@builtin` lists it.

**More tools.** `agent.servers` names servers with tools of your own, over MCP: a program, or
an address. The agent asks before it uses a tool that does not say that it only reads. One with
the name `spice` takes the place of the parser of results, and `{"spice": {"enabled": false}}`
switches that off.

**Skills.** A skill tells the agent how one kind of work is done: a folder with a file `SKILL.md`,
in the [form](https://agentskills.io) that other agents read, too. The one that has it verify
with the simulator is in `agent/skills`. Put your own into `.agents/skills` of the project, or into
`~/.agents/skills` for all of them: how you lay out a testbench, what a review of a cell has to look
at, which corners count. One with the name of ours, `verify-with-simulator`, takes its place.
`/skills` lists them and switches each of them on or off, and `$` in a message names one.

**Another agent.** `agent.command` puts an agent of your own in the place of this one: a program
that speaks the protocol of cli-tui on its input and output. `circuit-agent mcp` gives it the
tools for the circuit, over MCP, and it is told where the parser of results and the skills are. It
does not get the address and the key that you gave to the agent here, and `Alt+\` does not ask it.
How to connect a backend of cli-tui, step by step, and how to put it into the package:
[`agent/HANDOVER-cli-tui-backend.md`](agent/HANDOVER-cli-tui-backend.md). An agent that runs
elsewhere can have these tools, too: "Let Another Agent Ask About the Circuit" shows what goes
into its settings. While no window is open, it has the same tools for the files of a netlist.

**To work on it.** `agent/harness/go.mod` names the commit of cli-tui that is built in, and
`vendor/` beside it has a copy of that, which `build.sh` takes. To have the newest one, or a copy
of your own, and to run the tests:

```
cd editors/workbench/agent/harness                 # needs Go 1.26 or later
go mod edit -replace agenttui=github.com/Lang0722/cli-tui@main
go mod edit -replace agenttui=/path/to/cli-tui     # or this
go mod tidy && go mod vendor                       # after each change of go.mod, or of that copy
../../test.sh build programs agent
```

## The schematic

A netlist says what is connected, not where it stands. So this program makes a drawing
of its own for each level. (The one that the designer drew is there with "As in Virtuoso",
see [above](#use).) What its own drawing promises:

- Wires of two nets never lie on each other, and they meet only where they cross
  straight. Without a dot, a crossing is no connection.
- No wire passes through a symbol or a text, and no name stands so that it could be
  the name of another wire.
- What would be a long wire, or one across more than some others, is a name at each
  end. The same name is the same net, wherever it stands; point at one, and all of
  the net lights up.
- When a drawing is done, its connections are read back from its wires and names and
  compared with the netlist. If they ever differ, the line below the drawing says
  CAUTION and names the nets.

It follows the usual rules: current flows from the top to the bottom, signals from the
left to the right, the halves of a differential pair are mirrored, and switches and
coupling capacitors lie between their nets. In a test bench the sources stand on the
left of what they drive, and the loads on the right of what drives them. What would be
a long strip goes on in a second or third line, like a text, so that it can still be
read in the window. Of a level with many parts the largest is at the top left. The
cells of an array come after the rest: each is drawn the same way, and they stand in
even columns, in the order of their names.

| Symbol | |
|---|---|
| a bar with a name, or the symbol of ground | a supply: a net with the name of one (`VDD`, `vccd1`, `VSSIO`), if it is also used as one. `ENABLE_VDDIO`, which goes to gates, is a signal. In a test bench it is also what a voltage source gives to the supply pins of blocks, whatever its name |
| a pointed red box | a pin of the cell, with the direction that `*.PININFO` gives, or else the one that the transistors tell |
| `MM0 +3`, `×4` | four equal transistors in parallel |
| `pulse 0…1.8`, `ac 1` | what a source does; the panel has all of its numbers in words |
| a diamond | a controlled source (E, F, G, H) with its gain. One that the difference of two nets controls is a block |
| `XI0<3:0>`, a wide wire | the instances of an array, a bus. The bits are in the order of the instances: `y<0:3>` at `XI0<3:0>` is a reversed bus, and with `y<3…0>` some are missing or in another order. hspiceD writes the bit `d<0>` as `d_0`: where a block has very many pins, or where eight and more nets go to the same places, these are one pin and one wire as well, `d_<0:63>` |
| a block with "no elements" | the cell itself, when the netlist has only its pins (a black box) |
| a line opposite to the gate | the body (bulk) of a transistor, with the name of its net or the sign of ground. Where it is on the net of the source, or of the drain, the line leads to that one. Without a line, the netlist has only three pins |

A device of a PDK is often an X line (`XM1 d g s b nch_mac w=1u l=28n`), and foundries hide
what is behind it: the text between `.protect` and `.unprotect`, or `.prot` and `.unprot`, can be
encrypted, and the file can be missing. The designer has placed an NMOS all the same, so an NMOS
is drawn, with the size on its line, and the cell is not in the list of blocks. This is how one is
told from a block:

- The cell is in the netlist and has one transistor in it, alone or with its parasitics: it is
  that transistor. One of a PDK can be in a second cell, or be made of several.
- Nothing is seen of its inside: a name with `nmos`, `pfet`, `nch` ... tells it, or one that begins
  with `n` or `p` (`nlvt_ckt`, `p33`) if the line has a size, `w` and `l`, `nf` or `nfin`. Without
  such a name, ports called `d g s b` and a size do. (`ncap_25`, `pwell_res`, `npn_5` are no transistors.)
- What is an NMOS and what a PMOS, the card of the model tells, else the name, else the supplies that
  the bulks are on.
- With its pins in another order, such as `nch_unit b d g s`, it is a block, with its transistor inside.

A resistor, capacitor, diode or bipolar transistor of a PDK is told by the name of its cell.
Encrypted text is skipped, and the netlist around it is read. Under "Checks", a note names each file that
has some: a cell or a model that is missing can be in it.

For those who work on it: how a large drawing stays fast. A browser needs seconds for a hundred
thousand lines and texts. So of a drawing with many texts the page has only what is in the window or
near it (`media/pieces.js`). When it is so small that nobody can read its texts, the lines of all that
stands side by side are a few long paths (`media/sketch.js`), and what is selected, followed or under
the mouse lies over them. `media/symbols.js` and `media/copied.js` tell of each thing where it stands,
which nets it shows, and how it looks: two things with the same look have the same lines.
`media/canvas.js` works with that, and never asks the browser about a thing, as it may not be there.

Four small files beside it only answer, so they are tested without a page: how far the wheel and the
arrow keys move the drawing (`media/moves.js`), which colour a followed net has (`media/hues.js`),
what has changed outside of the window, and on which side (`media/edges.js`), and how the buttons fit
above the drawing (`media/bar.js`). What the keys, the mouse and the lists do in the whole page is
tested without a browser, too: `test/page.js` runs all of its scripts on a small document, where a test
says how large things are and when the next picture comes.

## The way to Virtuoso and back

For those who work on it. `bridge.js` has the protocol of the bridge, and finds those on this
machine: by the files that the bridge keeps, and among the processes of the user. `far.js` goes to
the one at an address, directly or through a tunnel of `ssh`. The end of that tunnel here is a
socket in a folder that only this user can open. `connect.js` is what the person sees of all this:
the dot on the button, the boxes that say what is wrong, and what they are asked for. The lines of
SKILL that go there are in `virtuoso.js`. It keeps for each schematic the Virtuoso in which it was
read, and a change goes to that one and no other, also when another way leads to it meanwhile. Until
the change is saved, only that one is asked how the schematic is: another Virtuoso that has it open
shows it without the change. What does not get there is a `Fault` (`bridge.js`). It tells whether
the question was sent (`isLost`): then nobody knows what has become of it, and only what does no
harm is asked again.

`jump.js` shows a schematic there, and `back.js` shows here what is selected there. What is
selected is always written in the same way, one thing or many (`media/picked.js`), and all of the
plugin and the page use that. In the menus of a right click, Virtuoso offers `CwbSend()`
(`virtuoso.il`). It writes the schematic, the way on which the designer went down to it, and all
that is selected into a file in the folder that this program has for its own data. All windows
look at that file (`post.js`), and the one that suits best takes it away and answers. So this
needs neither a port nor a program that listens, and it works without the bridge, too. A Virtuoso
on another machine keeps it, and is asked for it when the person comes back to a window here. It
gives it away only when it hears that it has come here: while it works on something, its answer
can come too late.

The button calls `CwbNetlist()`. It writes the netlist as a script of OCEAN does, with
`simulator('hspiceD)`, `design(…)` and `createNetlist(…)`, in a folder of its own, so that
nothing of ADE changes. Then it writes the same file as `CwbSend()`, with the place of the
netlist in it. hspiceD calls each netlist `input.ckt` and writes over the one before: so
`button.js` opens a copy with the name of the cell, and sees to it that no change of the person
is lost. When nobody has taken the file after 5 seconds, Virtuoso runs the line that starts this
program, in the way in which it ran last (`starter.js`), and waits a minute more. If one on
another machine was here last, it has five minutes instead, and nothing is started. When it does
not come, the next netlist starts one here again. Whoever has asked for something is told when
nobody came for it.

From a Virtuoso on another machine the netlist comes in parts through the bridge, unless both
have the same disk. The bridge gives an answer up that has not left it after 5 seconds. ssh takes
a megabyte at once, however slow the line is; on the direct way a part has 200 kB.

`CwbCopy()` tells how a schematic is drawn. It opens it for reading, without a window, and gives
back a record for each device, pin, wire, name and note, and for each symbol, once, with its figures
and texts. It is told from which files the copy that is here already was made. If none of them has
changed since, the answer is "same", and nothing is read: so one can ask often. A long answer comes
in parts, too (`CwbMore()`).

| In `circuit/` | |
|---|---|
| `copying.js` | asks for the schematic of the level that is open, and says when it is asked for again |
| `library.js` | from which schematic a cell of the netlist is, also when its library has another name here |
| `copies.js` | keeps the copies in the folder that this program has for its own data: the last 400, packed, and only this user can read them |
| `drawn.js` | finds out which device, wire and text of a copy is what in the netlist, and what is not the same. It gives a place to what only the netlist has |
| `media/copied.js` | makes a drawing of that, of the same kind as those of `media/schematic.js`. So the page does all with it that it does with those |

## How a change gets into Virtuoso

For those who work on it. Three things are compared: the netlist as Virtuoso wrote it, the netlist
as it is now, and the schematic. A change is made only where the schematic still has what the old
netlist had.

| In `circuit/` | |
|---|---|
| `base.js` | keeps the netlist as Virtuoso wrote it, with what has come into the schematics since then. Keeps the earlier ones, too, in which something was changed here that the new one lacks |
| `carry.js` | puts that into the new one, statement by statement and word by word. It compares three texts: the earlier netlist as Virtuoso wrote it, as it was here last, and the new one. In the end the engine has to find that nothing else is different from the new one |
| `src/view/changes.h` | tells what is different between two states of a netlist, in the words of the circuit |
| `names.js`, `form.js` | what something is called there: `xi1_0` is `I1<0>`, a net with another name in the netlist has its old one there, and `w=4e-6` is `4u` in the field `Wfg` of the form |
| `wires.js` | makes each change of the wires on paper first, works out what is connected then, and refuses one that would connect anything else |
| `update.js` | makes of all this the steps for one schematic, and says why something cannot be done |
| `virtuoso.js`, `virtuoso.il` | the way to Virtuoso, and what runs there. It looks again whether each step fits before it does the first one |
| `sync.js` | brings them together. `ahead.js` asks the person, and `media/ahead.js` shows the list |
| `test/` | a small SKILL (`skill.js`), a stand-in for Virtuoso on it (`cadence.js`, with the libraries in `library.js`) and a netlister. The tests change a netlist, bring that into the stand-in, write the netlist anew and compare the two. `window.js` is a stand-in for VS Code: in it the plugins run as a whole, with the real programs |

## How a change is seen, kept and shown

For those who work on it. The history gets a version when the netlist is read, when a text is saved,
when Virtuoso has written one, and when the agent has made an edit or a command of it has ended. The
agent tells which question it works on. When it is done, what is there now is compared with the last
version before that question, and only this is shown.

| In `circuit/` | |
|---|---|
| `history.js` | says when there is a new version, who made it and why, and what is different in the circuit then. The plugin of the agent tells it what the agent does (`begin`, `end`, `command`, `turn`) |
| `versions.js` | gives the versions to Git, and asks it for them. No other file calls Git. Its first comment says what is where in a repository |
| `comparison.js` | compares the netlist with another version, and decides when that is shown without being asked for |
| `past.js`, `restore.js` | an earlier version as it was then; the way back to one, one change taken back, and what `carry.js` brings over |
| `src/view/changes.h` | compares two circuits. `media/words.js` says it in words, which are the same at the symbols, in the lists, in the terminal and for the model |
| `media/chips.js` | what stands at the symbols, such as `W 4 → 6 µm`, where it covers as little as possible |
| `side.js`, `media/history.html`, `media/history.js` | the page on the left with the list of the versions: which one is in front, and what is asked for there |
| `media/changed.js`, `media/changes.js`, `media/versions.js` | the line above the drawing, the tab "Changes", and the list of the versions |
| `media/schematic.js` | draws a level `like` another drawing: what is in both stands on the same side of its neighbours, and is turned the same way. So "Before" looks like "Now", and a netlist that is read again with other values stands as it stood |

| In `agent/` | |
|---|---|
| `turns.js` | what belongs to one question, for the history |
| `edits.js` | takes the difference of each edit out of what the harness tells the terminal, and adds the one of all at the end |
| `changes.js` | the tools for the history and for the comparison, and what the model hears of changes that others have made |

An agent of your own (`agent.command`) has nothing to do for this: `turns.js` and `edits.js` work
with the messages that each harness of cli-tui sends, and the history sees which files a command has
written.

## Where keys are kept

The key for the model of the agent, and that of a bridge on another machine, are in the folder of
this program, `~/.config/Circuit Workbench`. Only you can open it, as with the keys for ssh. They are
not in the wallet of the desktop (KDE Wallet, GNOME Keyring), where VS Code has them: a wallet that is
locked, or not made yet, asks for a password in a window of the system, and the program stands still
until you have answered.

If you want them there all the same: `F1`, "Preferences: Configure Runtime Arguments" opens a file.
Write `"password-store": "gnome-libsecret"` into it, or `"kwallet5"`, or for KDE 4 `"kwallet"`, and
start the program again.

## The version of VS Code

1.89.1 (May 2024) is the newest one whose Electron (28) asks for no more than
glibc 2.17. Electron 29, in VS Code 1.90, asks for 2.18, and Electron 30 for
2.25. Microsoft's own download of 1.89.1 does not start on CentOS 7 either:
two of its native modules ask for glibc 2.28. `build.sh` compiles the native
modules for 2.17, with a compiler that brings the headers and link libraries of that
glibc and runs on CentOS 7 itself.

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
of the 89 bundled plugins. (The [history](#use) of a netlist is on the left, in
place of the hierarchy.) The menus "Selection" and "Go" made room for "Circuit",
and what only a programmer needs has left the other menus, the right click in a text
and the status bar; the command palette still has it.

In: the explorer, the editor with all that language plugins add to it, search, the extensions view,
the settings and the keyboard shortcuts, the command palette, themes, output, problems, and the
plugin interface. A plugin that calls a part that is out gets an error that says so ("This editor
has no notebooks."), and the rest of it works. VS Code hands a text above 50 MB to no plugin; here
the limit is 450 MB. The panel with the output, the problems and the agent opens on the right, not
at the bottom: a conversation needs height. It takes a quarter of the window, but at least some 45
columns of the terminal.

The program does not ask whether you trust the authors of a folder, as VS Code does. A
folder is not trusted until you say so (`F1`, "Manage Workspace Trust"): its settings cannot
name a program to start, and a plugin that asks for trust stays off in it. Then a box
says that some plugins are off, and its button "Manage" leads to the same page. The circuit
view and the HSPICE plugin work without it, and so does the agent, but it asks before each
change there, whatever `agent.approval` says.

A part that is missed can come back: its files leave `removed.txt`, and its
lines in `cut.patch` go back to what VS Code has. None was brought back yet.

## Limits

- A level with some hundred elements is larger than the window: it opens at a part of it, in a
  size that can be read, and `F` shows all of it. To choose the places of 1,000 elements takes up to
  1.5 s (of 1,000 equal cells 0.5 s), of 3,000 about 3 s, and of 10,000 about 4 to 10 s; the window
  goes on to answer meanwhile. As it is in Virtuoso, each of these is drawn in less than 1 s. (How long
  Virtuoso needs to tell what is in such a large one was not measured.) Once a level is there, it moves
  and zooms without a delay, also with all of it in view. Of a level with more than 10,000 only parts
  are drawn. The search, the checks, the table of devices and the agent work with a level of any size,
  and the list on the left has its first 100,000 blocks.
- Of a net, the first 60 connections of each kind are listed, and of the checks the
  first 1,000 errors, 1,000 warnings and 1,000 notes. The numbers beside them count all.
- A netlist above 450 MB is drawn, and a click in the drawing goes to its line. But no plugin gets
  its text: that has no tips, suggestions, marks or "Show schematic", and the drawing does not
  follow the cursor. In an unmodified VS Code this is so above 50 MB. One of 435 MB was tried: it
  is drawn after 22 seconds, and with its text the program needs 11 GB of memory.
- VS Code compares no texts above 50 MB. Of such a netlist, you see only the lines that are
  different, with some around them.
- A netlist that takes more than 1.5 s to be read is compared when the agent is done. After Virtuoso
  or another program has changed it, a line says so, and compares it when you click on it. After a
  question with one edit, all that is different was there in 12 s for a netlist of 115 MB, and in 22 s
  for one of 160 MB.
- The program knows who has changed a netlist only as far as it can see that. What you write with
  another editor is from "another program", and two changes between which it did not see the file
  are one version.
- At the end of an answer, the terminal shows up to 120 lines of what is different in the texts. The
  rest is behind "Text", above the drawing.
- The comparison leaves out `.alter` runs, what is in the model files of a PDK, and
  encrypted blocks. Where many equal parts are connected alike, it can tell a change of a
  connection in another way than it was made.
- The button "HSPICE Netlist" takes schematics: a config view, and what it says about other views
  of a cell, is not looked at. A session of OCEAN that you have set up by hand in the CIW is
  replaced by the one that writes the netlist. Its simulator is chosen again afterwards, the rest
  is not.
- The copy of a schematic has the places, figures and texts of Virtuoso, but the colours are those
  of this program. A schematic that is drawn on several sheets is not put together. The names, the
  values and the nets that a symbol shows (`cdsName()`, `cdsParam(1)`, `cdsTerm("D")`, `[@w]`) are
  there. A text for which a kit has a function of its own is left out.
- The copy and the update of a schematic, the button and the entry in the menus of Virtuoso were tried
  with a stand-in for Virtuoso that was written after the documentation of SKILL and the examples of the
  bridge. Where that leaves something open, the program takes both ways: what becomes of a name
  when its wire is deleted, what the net of an iterated device is called, and what a menu tells
  of its entries. A kit can have forms that it does not know; then the list says "By hand", and
  why. The wide wire of a bus is read, but not changed. Of a netlist above 64 MB no copy is kept,
  so nothing says what Virtuoso does not have yet.
- The operating point comes from the listing (`.lis`) and not from the waveform files. Tried
  with the 962 listings of `tests/hspice` that have one: all from HSPICE P-2019.06, and
  small. What HSPICE does not print has no value: `.tran` without `.op` gives only the
  voltages, and an inductor no current. Of a name, a listing has only the first eight letters.
  Two nets that look alike then are told apart by the voltages at the devices; where that
  is not possible, the net has no voltage, and the line above the drawing says so.
- The file with all schematics has up to 500 cells, and no drawing of a level with more
  than 500 elements.
- The agent was tried with a server that stands in for a model and gives prepared answers, in
  the forms that the sources and the documentation of vLLM, SGLang, Ollama, LiteLLM and others
  show: its page, its tools, the changes and the completion work with that. Not tried yet: a real
  server, and how well a model explains and completes a netlist. `agent.command` was tried with
  the demo of cli-tui and with small test programs.
- The test benches of the skill `verify-with-simulator` were not run with HSPICE itself yet, only
  with ngspice, through a translator that is not part of this repository. (`verify.test.js` runs them
  where there is an `hspice`.) What HSPICE makes of such commands is known from the listings of
  `tests/hspice`. FineSim and PrimeSim were not tried either: of these the skill says little, and
  sends the agent to their own help (`-h`).
- Of a result with 2 GB, a trace is read in 1 to 6 seconds, with less than 1 GB of memory. The way
  through WaveView, which FSDB needs, was not tried.
- A change that the agent asks about is drawn if its files belong to the netlist that is open. Of
  one that includes a file that is not there yet, you see only the lines until it is made.
- The icon is still the one of Code - OSS.
- Tried with the files of CentOS 7.5 on a Linux 3.8 kernel in an emulated
  machine, the agent too, but not yet on a real CentOS 7 desktop. Open VSX is set, but not tried.
