* tran_in_body: `.tran` in the body of a subckt
.subckt s a
r1 a 0 1k
.tran 1n 3n
.ends
v1 a 0 1
x1 a s
.print tran v(a)
.end
