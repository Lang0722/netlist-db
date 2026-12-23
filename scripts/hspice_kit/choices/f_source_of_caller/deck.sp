* f_source_of_caller: an F line in a body that names a source of the subckt that calls it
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
.op
.end
