* out_swept: a parameter that the analysis changes, in an output and in a measure
.param k=5
v1 a 0 pulse(0 1 0 10n 1n 10n 30n)
r1 a 0 1k
.tran 1n 10n sweep k 1 3 1
.print tran v(a) par('v(a)*k')
.meas tran m1 find v(a) at='k*1n'
.end
