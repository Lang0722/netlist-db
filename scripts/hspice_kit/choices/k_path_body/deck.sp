* k_path_body: a K line in a body that names an inductor of an instance below
.subckt s a b
l1 a b 1n
.ends
.option list
.subckt t p q
x1 p 0 s
l2 q 0 4n
k1 x1.l1 l2 0.5
.ends
v1 a 0 1
r1 a b 1k
r2 a c 1k
x5 b c t
.op
.end
