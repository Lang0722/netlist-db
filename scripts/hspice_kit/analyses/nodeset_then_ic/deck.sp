* nodeset_then_ic: `.nodeset` and then `.ic` of one node
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.nodeset v(n)=0.2
.ic v(n)=0.1
.tran 1n 2n
.op
.print tran v(n)
.end
