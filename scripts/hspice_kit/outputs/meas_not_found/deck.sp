* meas_not_found: measures that HSPICE ignores, or that fail
v1 a 0 pulse(0 1 1n 1n 1n 4n 10n)
r1 a 0 1k
.tran 0.1n 15n
.meas tran m1 max v(a) from=nosuch
.meas tran m2 when v(a)=nosuch
.meas tran m3 when v(a)=0.5 rise=first
.meas tran m4 param='nosuch*2'
.meas tran m5 max v(nosuch)
.meas tran m6 max i(nosuch)
.meas tran m7 max par('v(a)*nosuch')
.meas tran m8 max a
.meas tran m9 max vdb(a)
.meas tran m10 param='v(a)*2'
.meas tran m11 max v(a)
.meas tran m11 min v(a)
.meas tran m12 max v(a)
.end
