* ic_unknown: a node that no line has
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.ic v(nosuch)=0.1 v(n)=0.2
.tran 1n 2n
.op
.print tran v(n)
.end
