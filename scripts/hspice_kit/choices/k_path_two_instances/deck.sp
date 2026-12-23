* k_path_two_instances: a body with a K line of a path, with two instances
.option list
.subckt s a b
l1 a b 1n
.ends
.subckt t p q
x1 p 0 s
l2 q 0 4n
k1 x1.l1 l2 0.5
.ends
v1 a 0 1
r1 a b 1k
r2 a c 1k
r3 a d 1k
r4 a e 1k
x5 b c t
x6 d e t
.op
.end
