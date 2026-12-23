* tran_tstep: `tstep=1n tstop=5n`
v1 a 0 1
r1 a 0 1k
.tran tstep=1n tstop=5n
.print tran v(a)
.end
