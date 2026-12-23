* ic_connect: the node that `.connect` replaces
v1 a 0 1
r1 a n 1k
r2 k 0 1k
c1 n 0 1n
.connect n k
.ic v(k)=0.1
.tran 1n 2n
.op
.print tran v(n)
.end
