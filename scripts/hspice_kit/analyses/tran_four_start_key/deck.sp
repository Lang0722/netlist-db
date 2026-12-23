* tran_four_start_key: two pairs that go up, and a start between them
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 4n 1n 6n start=5n
.print tran v(b)
.meas tran m1 max v(b)
.meas tran m2 find v(b) at=9n
.end
