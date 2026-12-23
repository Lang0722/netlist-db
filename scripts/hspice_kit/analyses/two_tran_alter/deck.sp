* two_tran_alter: a `.tran` line in the deck and one in the `.alter` block
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 3n
.print tran v(b)
.meas tran m1 max v(b)
.alter
.tran 2n 6n
.end
