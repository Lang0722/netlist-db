* k_path_element_dot: a K line names an inductor that has a `.` in its own name
.subckt s a
l.1 a 0 1u
.ends
v1 c 0 1
r1 c a 1k
x1 a s
l2 b 0 1u
r2 b 0 1k
k1 x1.l.1 l2 0.5
.op
.end
