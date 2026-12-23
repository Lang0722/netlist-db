* k_path: a K line that couples the inductors of two instances
.subckt s a b
l1 a b 1n
.ends
.option list
v1 a 0 1
r1 a b 1k
r2 a c 1k
x1 b 0 s
x2 c 0 s
k1 x1.l1 x2.l1 0.5
.op
.end
