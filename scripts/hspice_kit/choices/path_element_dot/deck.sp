* path_element_dot: the path of an element that has a `.` in its own name
.subckt s a
r.1 a n.2 1k
r2 n.2 0 1k
.ends
v1 a 0 2
x1 a s
.dc v1 2 2 1
.print dc i(x1.r.1) v(x1.n.2) i(x1.r2)
.end
