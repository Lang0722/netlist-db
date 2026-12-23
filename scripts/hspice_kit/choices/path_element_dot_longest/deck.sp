* path_element_dot_longest: two devices have the path `x0.ra.rb.rc`; no instance is named `x0.ra.rb`
.subckt cell a
rb.rc a 0 2k
.ends
.subckt wrap a
ra.rb.rc a 0 1k
.ends
v1 a 0 2
x0 a wrap
x0.ra a cell
.dc v1 2 2 1
.print dc i(x0.ra.rb.rc) i(v1)
.end
