* tran_runlvl_pairs: `runlvl=(0 1 5n 5)`
v1 a 0 1
r1 a 0 1k
.tran 1n 10n runlvl=(0 1 5n 5)
.print tran v(a)
.end
