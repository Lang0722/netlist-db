* e_path: an E line that is controlled by a node of an instance
.subckt s a
r1 a n 1k
r2 n 0 1k
.ends
v1 a 0 1
x1 a s
e1 c 0 x1.n 0 2
r2 c 0 1k
.op
.end
