* path_element_dot_owner_rev: `x0` has the device `ra.rb`; the instance `x0.ra` is made first and has no `rb`
.subckt cell a
rc a 0 2k
.ends
.subckt wrap a
ra.rb a 0 1k
.ends
v1 a 0 2
x0.ra a cell
x0 a wrap
.dc v1 2 2 1
.print dc i(x0.ra.rb) i(x0.ra.rc)
.end
