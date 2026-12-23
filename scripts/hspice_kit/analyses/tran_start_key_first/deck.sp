* tran_start_key_first: the three keys, `start=` first
v1 a 0 1
r1 a 0 1k
.tran start=2n step=1n stop=5n
.print tran v(a)
.end
