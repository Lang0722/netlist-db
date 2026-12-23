* tran_stop_step: `stop=10n step=1n`
v1 a 0 1
r1 a 0 1k
.tran stop=10n step=1n
.print tran v(a)
.end
