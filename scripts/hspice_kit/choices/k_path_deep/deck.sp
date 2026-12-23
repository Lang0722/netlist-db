* k_path_deep: a K line that names an inductor two instances below
.option list
.subckt s a b
l1 a b 1n
.ends
.subckt t p
x1 p 0 s
.ends
v1 a 0 1
r1 a b 1k
r2 a c 1k
x5 b t
l2 c 0 4n
k1 x5.x1.l1 l2 0.5
.op
.end
