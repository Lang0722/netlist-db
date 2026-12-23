* k_path_unknown_mixed: a K line with a path that no instance has, and an inductor of its level
.option list
.subckt s a b
l1 a b 1n
.ends
v1 a 0 1
r1 a b 1k
r2 a c 1k
x1 b 0 s
l2 c 0 4n
k1 x1.l9 l2 0.5
.op
.end
