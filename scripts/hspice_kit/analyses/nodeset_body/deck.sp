* nodeset_body: `.nodeset` in the body of a latch, with a parameter of the instance
.subckt latch k=1
e1 a 0 vol='-1*tanh(5*v(b))'
e2 b 0 vol='-1*tanh(5*v(a))'
r1 a 0 1k
r2 b 0 1k
.nodeset v(a)='k*0.9' v(b)='-0.9*k'
.ends
x1 latch
x2 latch k=-1
r1 x1.a 0 1k
r2 x2.a 0 1k
.op
.end
