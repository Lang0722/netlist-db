* A ring oscillator, a VCO: does it start, how fast is it, how far does it swing, does it stop
* Claims for this one: it runs when en is high and stands still when en is low; the frequency is that of five stages.
* The edge of en starts it. An oscillator without such an input needs a push, as .ic v(xdut.s1)=0, since the
* simulator can find the balance in which nothing moves. For a VCO, sweep the control voltage: .tran ... sweep tb_vc 0.4 1 0.1
.include 'ring_osc.sp'
.param tb_vdd=1.2
.option post=1 probe

vvdd vdd 0 tb_vdd
ven en 0 pwl(0 0 1n 0 1.02n tb_vdd 6n tb_vdd 6.02n 0)
xdut en out vdd 0 ring_osc
cload out 0 5f

.tran 1p 8n
.probe tran v(en) v(out) v(xdut.s*)
* the time of ten periods, not of the first one
.meas tran t_ten trig v(out) val='tb_vdd/2' rise=5 targ v(out) val='tb_vdd/2' rise=15
.meas tran freq param='10/t_ten'
.meas tran vhigh max v(out) from=3n to=5n
.meas tran vlow min v(out) from=3n to=5n
.meas tran swing_off pp v(out) from=7n to=8n
.end
