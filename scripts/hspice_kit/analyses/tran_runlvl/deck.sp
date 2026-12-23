* tran_runlvl: `runlvl=5n`: whether it is the start
v1 a 0 1
r1 a 0 1k
.tran 1n 10n runlvl=5n
.print tran v(a)
.end
