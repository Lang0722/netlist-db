* tran_start_is_stop: `start=` that is the stop
v1 a 0 1
r1 a 0 1k
.tran 1n 5n start=5n
.print tran v(a)
.end
