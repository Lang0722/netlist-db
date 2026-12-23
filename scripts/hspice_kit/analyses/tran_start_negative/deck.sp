* tran_start_negative: `start=-1n`
v1 a 0 1
r1 a 0 1k
.tran 1n 5n start=-1n
.print tran v(a)
.end
