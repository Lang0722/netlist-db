# HSPICE, FineSim and PrimeSim

They read the same netlist. HSPICE is the most accurate one and right for a block. FineSim and PrimeSim are for circuits that take HSPICE too long. Take the one that the person uses for this circuit; if several are there and nothing tells, take HSPICE for a block.

## Find it

1. `AGENTS.md`, a README, a Makefile or a run script in the folder of the netlist often have the command. ADE writes one beside its netlist, often `runSimulation`.
2. `command -v hspice finesim primesim`: commands run in bash, with the environment of the person.
3. If nothing is found, it may be set up only in their own shell or as a module: `tcsh -ic 'which hspice finesim primesim'`, `bash -lc 'module avail' 2>&1 | grep -iE 'hspice|finesim|primesim'`.
4. If that finds nothing, ask once: "How do you start HSPICE here?" Do not search the whole disk, and do not guess paths.

Many places start simulations over a queue (`bsub`, `qsub`, `srun`). If their script does so, do it, too: with `bsub -I` the command waits for the job.

## Run it

Start it in the folder of the testbench (`workdir`), as a plain command without `cd`, `&&` or `>`: then the person can allow the simulator for the rest of the conversation, and is not asked each time. A run that takes longer than the command waits goes on in the background. Look after it; do not start it a second time.

| | Command | Writes |
|---|---|---|
| HSPICE | `hspice -i tb.sp -o tb`, with `-mt 4` on four threads | `tb.lis`; `tb.tr0`, `tb.ac0`, `tb.sw0` (waves of `.tran`, `.ac`, `.dc`); `tb.mt0`, `tb.ma0`, `tb.ms0` (their measurements) |
| FineSim | `finesim tb.sp`, with `-spice` for the accurate mode and `-np 4` on four processors | its log, waves and measurements beside the deck |
| PrimeSim | see `primesim -h` | |

- The number at the end counts the runs: a deck with `.alter` writes `tb.tr1`, `tb.mt1` and so on.
- "PrimeSim HSPICE" is HSPICE: its command is `hspice`.
- FineSim and PrimeSim differ from version to version. Look at the help of the program (`-h`) or at the documentation in its installation before you use an option that is not in this table. Never guess one.
- The decks of this skill are written for HSPICE. If another simulator does not accept a line, change the line in your deck, not the netlist.

## Read what it wrote

First whether it ran, then the numbers, then the waves.

1. The end of the listing: `***** job concluded` or `***** job aborted`. In between, search for `**error**`, `**warning**` and `Warning:'`. Some warnings matter: an output that was not found, a parameter that is not defined, and the nets that hang open. HSPICE lists these below `Warning:'1 connection nodes' occurs 2 times`, `Warning:'No DC path nodes'`, `Warning:'No Tran path '` and `Warning:'Floating bulk'`, one net to a line, with the cell that it is in.
2. `read_measures` on `tb.mt0`, `tb.ms0`, `tb.ma0`.
3. `list_traces`, then `extract` on the waves: HSPICE with `.option post=1` or `post=2`, and `.raw` files. FineSim and PrimeSim often write FSDB, which can be read only if WaveView is installed: then rely on `.measure`, or look in the documentation of the simulator for the option that writes `.tr0` files.

For the person, make a picture of the one curve that shows the most. If the waves cannot be read, the measurements are enough: leave the picture out.

## When it stops

| The listing says | What it is |
|---|---|
| `unable to open file` | the path of an `.include` or `.lib`. A relative one is looked for beside the file that has the line, then where the simulator was started. `~` and `$NAME` in a path do not work |
| `Definition of model/subckt "…" is not found` | an include is missing, or the library section of the corner |
| `Undefined parameter or function definition "…"` | the cell uses a parameter from the level above it: give it a value with `.param` in the testbench |
| `Number of nodes mismatch` | the nets of your `X` line do not match the ports |
| `duplicated subckt definition` | the cell comes in twice: the netlist and the saved cell, or two saved cells |
| `attempts to redefine`, `duplicate element` | two elements with one name in the same level |
| `syntax error at or before "…"` | the line that it names; often a `.measure` |
| `no tran outputs specified` | a `.probe` is missing |
| `Warning:'No DC path nodes'`, `Warning:'1 connection nodes'`, `has no DC path to ground` | the nets in the list below it hang open: a floating gate, or a net with one connection. In your testbench: a port without a source. In the cell: a finding |
| `internal timestep too small`, `no convergence` | first look for a floating net or a source with an edge of 0 s. Then help with `.ic` or `.nodeset`. Do not loosen the tolerances until it runs through |
| a licence that cannot be checked out | wait or ask. Do not start it again and again |

After three attempts at the same error stop, and tell the person the message and what you tried.
