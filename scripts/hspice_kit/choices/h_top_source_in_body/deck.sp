* h_top_source_in_body: an H line in a body that names a source of the top level
.subckt low c
h1 c 0 v1 2k
r2 c 0 1k
.ends
i1 0 a 1m
v1 a b 0
r1 b 0 1k
x5 c low
.op
.end
