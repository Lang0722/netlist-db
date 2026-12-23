* pass_two_paths
.subckt cell a b w=2
r1 a b 1k
.ends
.subckt mid a b
x1 a b cell w='k*2'
.ends
v1 1 0 1
x1 1 0 mid k=3
x2 1 0 mid
.op
.end
