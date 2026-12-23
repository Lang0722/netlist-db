* tran_start_first: `start=` before the numbers
v1 a 0 1
r1 a 0 1k
.tran start=2n 1n 5n
.print tran v(a)
.end
