Review the current changes. If this folder is in a git repository, look at what is not committed yet (`git status`, `git diff`); if it is not, or nothing has changed, review the netlist that is open.

Look for what makes the circuit fail or behave otherwise than intended: a wrong net, a wrong bulk, swapped ports, a cell whose ports changed while its instances did not, a size or a unit that cannot be meant, a floating gate, a net with one connection, a missing model or include, a measurement that measures something else than its name says. Check each finding in the circuit before you report it.

Report the findings with the most serious first, each with its place (`file:line`, and the path of the element) and what goes wrong because of it. If there are none, say so. Change nothing.
