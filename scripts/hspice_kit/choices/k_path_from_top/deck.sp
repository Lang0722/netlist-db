* k_path_from_top: a K line in a body that names an inductor by its path from the top level
.option list
.subckt s a b
l1 a b 1n
.ends
.subckt body q
l2 q 0 4n
k1 x1.l1 l2 0.5
.ends
v1 a 0 1
r1 a b 1k
r2 a c 1k
x1 b 0 s
x5 c body
.op
.end
