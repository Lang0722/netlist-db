* path_element_dot_owner: the same, and an instance has the name before the last `.`
.subckt s a
r.1 a 0 1k
.ends
.subckt t a
r9 a 0 4k
.ends
v1 a 0 2
x1 a s
x1.r a t
.dc v1 2 2 1
.print dc i(x1.r.1) i(x1.r.r9)
.end
