* k_path_mixed: a K line that couples an inductor of its level and one of an instance
.subckt s a b
l1 a b 1n
.ends
.option list
v1 a 0 1
r1 a b 1k
r2 a c 1k
x1 b 0 s
l2 c 0 4n
k1 l2 x1.l1 0.5
.op
.end
