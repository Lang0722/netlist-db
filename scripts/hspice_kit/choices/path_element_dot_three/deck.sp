* path_element_dot_three: a device with two `.` in its name, and no instance has a name before one of them
.subckt wrap a
ra.rb.rc a 0 1k
.ends
v1 a 0 2
x0 a wrap
.dc v1 2 2 1
.print dc i(x0.ra.rb.rc)
.end
