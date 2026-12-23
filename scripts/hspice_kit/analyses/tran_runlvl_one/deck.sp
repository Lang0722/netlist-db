* tran_runlvl_one: `runlvl=5`
v1 a 0 1
r1 a 0 1k
.tran 1n 10n runlvl=5
.print tran v(a)
.end
