* an X line whose override names itself, in a subckt, default parhier
.subckt cell a b w=1k
r1 a b w
.ends
.subckt outer a b
x1 a b cell w='w*2'
.ends
xo 1 0 outer
v1 1 0 1
.op
.end
