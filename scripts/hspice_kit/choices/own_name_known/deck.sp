* the same with a parameter of the name in the outer subckt
.subckt cell a b w=1k
r1 a b w
.ends
.subckt outer a b w=3k
x1 a b cell w='w*2'
.ends
xo 1 0 outer
v1 1 0 1
.op
.end
