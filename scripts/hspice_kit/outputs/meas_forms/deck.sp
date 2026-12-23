* meas_forms: the forms of a measure that HSPICE reads
.param k=0.5
v1 a 0 pwl(0 0 10n 1)
r1 a b 1k
r2 b 0 1k
.tran 1n 10n
.meas tran m1 trig v(a) val=0.1 rise=1 targ v(b) val='k/2' cross=last
.MEAS TRAN M2 TRIG AT = 1N TARG V(A) RISE 1 VAL 0.5 TD=0
.mea tran m3 trig v(a)=0.1 rise=1 targ v(b)=0.25 rise=1 reverse
.measure tran m4 when v(a)=0.5 cross=1
.me tran m5 when v(a)=v(b) td=1n
.meas tran m6 when par('v(a)-v(b)')='k/2' rise=1
.meas tran m7 find v(b) at=5n
.meas tran m8 find par('v(a)*2') when v(b) val=0.25 rise=1
.meas tran m9 deriv v(a) at=5n
.meas tran m10 derivative v(a) when v(a)=0.5
.meas tran m11 avg v(a), from=2n, to=4n
.meas tran m12 integral i(v1)
.meas tran m13 rms 'v(a)*2' goal=1 weight=2 minval=1n
.meas tran m14 err1 v(a) v(b) ymin=0.1
.meas tran m15 param='m7*2'
.meas tran m16 param = m7*2
.meas tran m17=param('m7+m9')
.meas m18 max power print=1
.end
