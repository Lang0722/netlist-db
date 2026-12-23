* k_one_inductor_twice: a K line that couples an inductor with itself
.option list
v1 a 0 1
r1 a b 1k
l1 b 0 1n
k1 l1 l1 0.5
.op
.end
