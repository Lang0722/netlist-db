* connect_hier_name: a hierarchical name (.connect m x1.n), which the manual forbids
.option node
.subckt cell a b
r1 a n 1k
r2 n b 1k
.ends
v1 in 0 2
x1 in 0 cell
r3 m 0 1k
.connect m x1.n
.op
.end
