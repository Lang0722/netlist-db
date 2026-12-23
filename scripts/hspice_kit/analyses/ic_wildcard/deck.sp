* ic_wildcard: a name with a `*`, `v(n*)`
v1 a 0 1
r1 a n1 1k
r2 n1 n2 1k
r3 n2 0 1k
c1 n1 0 1n
c2 n2 0 1n
.ic v(n*)=0.1
.tran 1n 2n
.op
.print tran v(n1) v(n2)
.end
