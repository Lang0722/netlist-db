* f_source_two_callers: a body with such an F line in two instances of two subckts
.subckt low c
f1 0 c v1 2
r2 c 0 1k
.ends
.subckt mid a c
v1 a b 0
r1 b 0 1k
x1 c low
.ends
.subckt mid2 a c
v1 a b 0
r1 b 0 1k
x1 c low
.ends
i1 0 a 1m
x5 a c mid
i2 0 d 3m
x6 d f mid2
.op
.end
