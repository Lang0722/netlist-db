* ic_branch: `.ic` in the branches of an `.if` block
.param k=1
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.if (k==1)
.ic v(n)=0.1
.else
.ic v(n)=0.2
.endif
.tran 1n 2n
.op
.print tran v(n)
.end
