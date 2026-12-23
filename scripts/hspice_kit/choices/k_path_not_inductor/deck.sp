* k_path_not_inductor: a K line whose path is a resistor of an instance
.option list
.subckt s a b
l1 a b 1n
r7 a b 1k
.ends
v1 a 0 1
r1 a b 1k
r2 a c 1k
x1 b 0 s
l2 c 0 4n
k1 x1.r7 l2 0.5
.op
.end
