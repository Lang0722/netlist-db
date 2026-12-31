# Results of simulations

The tools `mcp__spice__…` read what a simulator has written: waveforms (`.tr0` of a transient, `.sw0` of a DC sweep, `.ac0`, `.raw` of other simulators) and the values of `.measure` (`.mt0`, `.ms0`, `.ma0`). Read such files with these tools and never as text. The number at the end counts the runs of one file. They lie beside the file that was simulated, or where its command put them.

- A result shows the netlist as it was then. If the netlist is newer, say so, or simulate again.
- The nets have the names of the simulator, in small letters and with dots: `v(xldo.gate)`, `i(vdd)`, `i1(xldo.m1)`. A trace that was not saved is not there: a `.probe` in the next run brings it.
- The `mean` of a summary (`output` "summary") is the average over time, or over what is swept, as `.measure` gives it with `avg`. With `xrange` it goes from the first to the last point inside the window, and `x_range` names the two. If they are far from the ends of the window, let the simulator measure it: `.measure tran i_avg avg i(vvdd) from=… to=…`.
- For yourself take text, with the traces and the part of the time that the question needs: of a signal that swings, a few periods (`xrange`). For the person make a picture (`output` "png") where a curve shows more than a number: they see it beside the schematic at once.
