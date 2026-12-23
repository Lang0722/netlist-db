* f_source_below: an F line that names a source that only an instance has
.subckt low a
v1 a b 0
r1 b 0 1k
.ends
i1 0 a 1m
x5 a low
f1 0 c v1 2
r2 c 0 1k
.op
.end
