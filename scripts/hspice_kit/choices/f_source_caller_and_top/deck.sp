* f_source_caller_and_top: an F line in a body, with a source of its name in the caller and one at the top level
.subckt low c
f1 0 c v1 2
r2 c 0 1k
.ends
.subckt mid a c
v1 a b 0
r1 b 0 1k
x1 c low
.ends
i1 0 a 1m
x5 a c mid
i2 0 d 3m
v1 d e 0
r3 e 0 1k
.op
.end
