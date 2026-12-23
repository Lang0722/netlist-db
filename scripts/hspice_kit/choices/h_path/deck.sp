* h_path: an H line that names a source of an instance
.subckt s a b
v1 a b 0
.ends
i1 0 a 1m
x1 a b s
r1 b 0 1k
h1 c 0 x1.v1 2k
r2 c 0 1k
.op
.end
