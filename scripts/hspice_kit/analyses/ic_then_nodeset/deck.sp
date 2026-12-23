* ic_then_nodeset: `.ic` and then `.nodeset` of one node
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.ic v(n)=0.1
.nodeset v(n)=0.2
.tran 1n 2n
.op
.print tran v(n)
.end
