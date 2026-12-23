* path_element_dot_two: a device with two `.` in its name, and an instance with the name before the first one
.subckt cell a
rc a 0 2k
.ends
.subckt wrap a
ra.rb.rc a 0 1k
.ends
v1 a 0 2
x0 a wrap
x0.ra a cell
.dc v1 2 2 1
.print dc i(x0.ra.rb.rc) i(x0.ra.rc)
.end
