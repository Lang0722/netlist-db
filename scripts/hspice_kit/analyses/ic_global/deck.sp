* ic_global: a `.global` node in a body
.global vdd
.subckt s p
r1 p 0 1k
r2 vdd 0 1k
c1 vdd 0 1n
.ic v(vdd)=0.1
.ends
v1 a 0 1
r1 a vdd 1k
x1 a s
.tran 1n 2n
.op
.print tran v(vdd)
.end
