* k_top_inductor_in_body: a K line in a body that names an inductor of the top level
.option list
.subckt t q
l2 q 0 4n
k1 l1 l2 0.5
.ends
v1 a 0 1
r1 a b 1k
r2 a c 1k
l1 b 0 1n
x5 c t
.op
.end
