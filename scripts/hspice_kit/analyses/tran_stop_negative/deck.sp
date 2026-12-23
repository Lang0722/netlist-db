* tran_stop_negative: `.tran 1n -5n`
v1 a 0 1
r1 a 0 1k
.tran 1n -5n
.print tran v(a)
.end
