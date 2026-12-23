* path_node_two_levels: a node with two `.` in its name, and an instance with the name before each of them
.subckt cell a
rc a n 1k
.ends
.subckt wrap a
r1 a b.c.d 1k
r2 b.c.d 0 1k
.ends
v1 a 0 2
x0 a wrap
x0.b a cell
x0.b.c a cell
.dc v1 2 2 1
.print dc v(x0.b.c.d) v(x0.b.c.n) v(x0.b.n)
.end
