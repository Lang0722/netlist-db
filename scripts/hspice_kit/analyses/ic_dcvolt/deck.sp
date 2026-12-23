* ic_dcvolt: `.dcvolt`, the other name of `.ic`
v1 a 0 1
r1 a n 1k
r2 n 0 1k
c1 n 0 1n
.dcvolt v(n)=0.1
.tran 1n 2n
.op
.print tran v(n)
.end
