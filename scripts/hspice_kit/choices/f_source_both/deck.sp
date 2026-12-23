* f_source_both: an F line in a body, with a source of its name in the body and one at the top level
.subckt low a c
v1 a b 0
r1 b 0 1k
f1 0 c v1 2
r2 c 0 1k
.ends
i1 0 a 1m
x5 a c low
i2 0 d 3m
v1 d e 0
r3 e 0 1k
.op
.end
