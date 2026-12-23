* path_connect_body: from outside, the node that a `.connect` in the body replaces
.subckt s a
r1 a n 1k
r2 k 0 1k
.connect n k
.ends
v1 a 0 4
x1 a s
r3 x1.k 0 1k
r4 x1.k 0 1k
r5 x1.n 0 1k
.op
.end
