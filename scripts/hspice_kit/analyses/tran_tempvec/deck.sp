* tran_tempvec: `tempvec=(0 25 5n 75)`
v1 a 0 1
r1 a 0 1k tc1=0.01
.tran 1n 10n tempvec=(0 25 5n 75)
.print tran i(r1)
.end
