* A bias generator, a mirror, a reference current: which current, and is there a second state without any
* Claims for this one: mn1 carries the current that rs and the ratio 1:4 of mn1 and mn2 set, and it starts with the supply.
* Two copies: one comes up with its supply, the other one is held in the state without current until time 0 and then left alone.
* If the second one stays at zero, the circuit has two states and needs a start-up device.
.include 'bias_gen.sp'
.param tb_vdd=1.8
.option post=1 probe

vvdd1 vdd1 0 pwl(0 0 10u tb_vdd)
xdut1 vbn1 vdd1 0 bias_gen
vvdd2 vdd2 0 tb_vdd
xdut2 vbn2 vdd2 0 bias_gen
.ic v(vbn1)=0 v(vbn2)=0 v(xdut2.nref)=tb_vdd v(xdut2.nsrc)=0

.tran 10n 100u
.probe tran v(vdd1) v(vbn1) v(vbn2) i1(xdut1.mn1) i1(xdut2.mn1)
.meas tran i_ramp find i1(xdut1.mn1) at=99u
.meas tran v_ramp find v(vbn1) at=99u
.meas tran i_dead find i1(xdut2.mn1) at=99u
.end
