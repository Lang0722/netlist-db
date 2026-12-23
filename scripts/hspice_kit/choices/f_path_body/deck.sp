* f_path_body: an F line in a body that names a source of an instance below
.subckt s a b
v1 a b 0
.ends
.subckt t a c
x1 a b s
r1 b 0 1k
f1 0 c x1.v1 2
r2 c 0 1k
.ends
i1 0 a 1m
x5 a c t
.op
.end
