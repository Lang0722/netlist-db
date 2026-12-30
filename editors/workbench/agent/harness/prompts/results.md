# Results of simulations

The tools `mcp__spice__…` read what a simulator has written: waveforms (`.tr0` of a transient, `.sw0` of a DC sweep, `.ac0`, `.raw` of other simulators) and the values of `.measure` (`.mt0`, `.ms0`, `.ma0`). Read such files with these tools and never as text. The number at the end counts the runs of one file. They lie beside the file that was simulated, or where its command put them.

- A result shows the netlist as it was then. If the netlist is newer, say so, or simulate again.
- The nets have the names of the simulator, in small letters and with dots: `v(xldo.gate)`, `i(vdd)`, `i1(xldo.m1)`. A trace that was not saved is not there: a `.probe` in the next run brings it.
- `mean` in a summary is the mean of the points, and at an edge a simulator takes many of them: of a supply current it can be wrong by ten times. An average over time comes from the simulator, `.measure tran i_avg avg i(vvdd) from=… to=…`.
- For yourself take text, with the traces and the part of the time that the question needs: of a signal that swings, a few periods (`xrange`). For the person make a picture (`output` "png") where a curve shows more than a number: they see it beside the schematic at once.
