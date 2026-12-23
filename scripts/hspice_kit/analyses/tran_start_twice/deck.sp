* tran_start_twice: `start=` twice
v1 a 0 1
r1 a 0 1k
.tran 1n 5n start=2n start=3n
.print tran v(a)
.end
