* tran_four_start: four numbers and `start=`
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 10n 4n 0.5n start=2n
.print tran v(b)
.end
