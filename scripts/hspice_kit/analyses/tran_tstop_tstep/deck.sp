* tran_tstop_tstep: `tstop=5n tstep=1n`
v1 a 0 1
r1 a 0 1k
.tran tstop=5n tstep=1n
.print tran v(a)
.end
