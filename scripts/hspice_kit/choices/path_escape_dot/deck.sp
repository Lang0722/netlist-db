* path_escape_dot: is `x1\.n` the node `n` of `x1`
.subckt s a
r1 a n 1k
r4 n 0 1k
.ends
v1 a 0 4
x1 a s
r2 x1\.n 0 1k
r3 x1\.n 0 1k
.op
.end
