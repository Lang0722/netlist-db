* path_connect_port: from outside, a port that a `.connect` in the body replaces
.subckt s p
r1 n 0 1k
r2 p 0 1k
.connect n p
.ends
v1 a 0 1
x1 a s
r3 x1.n 0 1k
r4 x1.n 0 1k
r5 x1.p 0 1k
r6 x1.p 0 1k
.op
.end
