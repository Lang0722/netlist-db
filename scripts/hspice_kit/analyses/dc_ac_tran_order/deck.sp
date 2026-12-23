* dc_ac_tran_order: one line of each kind, `.tran` first
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
c1 b 0 1p
.tran 1n 3n
.ac lin 2 1k 2k
.dc v1 0 1 1
.op
.print tran v(b)
.print dc v(b)
.print ac vm(b)
.end
