* k_path_element_dot_owner: the same, and `x1.l` is an instance that has no such inductor
.subckt s a
l.1 a 0 1u
.ends
.subckt t a
l9 a 0 1u
.ends
v1 c 0 1
r1 c a 1k
x1 a s
x1.l a t
l2 b 0 1u
r2 b 0 1k
k1 x1.l.1 l2 0.5
.op
.end
