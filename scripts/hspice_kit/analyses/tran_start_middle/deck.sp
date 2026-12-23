* tran_start_middle: `start=` between the numbers
v1 a 0 1
r1 a 0 1k
.tran 1n 4n start=2n 2n 10n
.print tran v(a)
.end
