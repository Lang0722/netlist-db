* meas_edges: the edges of a measure, with a parameter that has the name last
.param last=2 k=2
v1 a 0 pulse(0 1 1n 1n 1n 4n 10n)
r1 a b 1k
r2 b 0 1k
.tran 0.1n 40n
.meas tran w1 when v(a)=0.5 rise=k
.meas tran w2 when v(a)=0.5 rise=1.5
.meas tran w3 when v(a)=0.5 rise=0
.meas tran w4 when v(a)=0.5 rise=last
.meas tran w5 when v(a)=0.5 rise=-1
.meas tran w6 when v(a)=0.5 rise=-2
.meas tran w7 when v(a)=0.5 rise=-3
.meas tran w8 when v(a)=0.5 rise=1 fall=2
.meas tran g1 trig v(a) val=0.5 rise=-1 targ v(b) val=0.2 rise=1
.meas tran g2 trig v(a) val=0.5 rise=-2 targ v(b) val=0.2 rise=1
.meas tran h1 trig at=0 targ v(a) val=0.5 rise=-1
.meas tran h2 trig at=0 targ v(a) val=0.5 rise=-2
.end
