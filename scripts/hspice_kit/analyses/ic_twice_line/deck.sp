* ic_twice_line: one node twice in one line
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.ic v(n)=0.1 v(n)=0.2
.tran 1n 2n
.op
.print tran v(n)
.end
