* ic_param: a parameter with no quotes, `v(n)=k`
.param k=0.1
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.ic v(n)=k
.tran 1n 2n
.op
.print tran v(n)
.end
