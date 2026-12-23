* meas_trig_only: trig with no targ
v1 a 0 pulse(0 1 1n 1n 1n 3n 10n)
r1 a b 1k
r2 b 0 1k
.tran 0.1n 30n
.meas tran m1 trig v(a) val=0.5 rise=1
.end
