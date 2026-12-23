* meas_numbers: the numbers of measures
.param vdd=1 k=2
v1 a 0 pulse(0 1 1n 1n 1n 4n 10n)
r1 a b 1k
r2 b 0 1k
v2 c 0 pulse(-1 1 1n 1n 1n 4n 10n)
r3 c 0 1k
.tran 0.1n 40n
.meas tran t1 trig at=0 targ v(a) val='vdd/2' rise=k
.meas tran t2 trig at=0 targ v(a) val=0.9 val=0.1 rise=1
.meas tran t3 trig v(a) val=0.5 rise=2 targ v(b) val=0.25 fall=1 td=trig
.meas tran t4 trig v(a) at=1n val=0.3 targ v(a) val=0.5 rise=1
.meas tran t5 trig at=0 targ v(c) rise=2
.meas tran t6 when v(a)='v(b)+k*0.2' rise=1
.meas tran m1 max v(a) from=t6 to='t7*k'
.meas tran t7 when v(a)=0.2 rise=1
.meas tran k max v(b)
.meas tran m2 param='k*10'
.meas tran m3 max v(a) from=3n to=1n
.probe tran y=par('v(a)*2') z=par('m1*2')
.meas tran m4 max par('y*2')
.end
