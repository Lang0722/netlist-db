* f_top_source_in_body: an F line in a body that names a source of the top level
.subckt t c
f1 0 c v1 2
r2 c 0 1k
.ends
i1 0 a 1m
v1 a b 0
r1 b 0 1k
x5 c t
.op
.end
