* f_path_from_top: an F line in a body that names a source by its path from the top level
.subckt s a b
v1 a b 0
.ends
.subckt t c
f1 0 c x1.v1 2
r2 c 0 1k
.ends
i1 0 a 1m
x1 a b s
r1 b 0 1k
x5 c t
.op
.end
