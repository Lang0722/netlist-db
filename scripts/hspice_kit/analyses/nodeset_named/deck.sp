* nodeset_named: `.nodeset ... subckt=`
.subckt latch t
e1 a 0 vol='-1*tanh(5*v(b))'
e2 b 0 vol='-1*tanh(5*v(a))'
r1 a 0 1k
r2 b 0 1k
r3 a t 1k
.ends
x1 t1 latch
x2 t2 latch
r1 t1 0 1k
r2 t2 0 1k
.nodeset v(a)=-0.9 v(b)=0.9 subckt=latch
.op
.end
