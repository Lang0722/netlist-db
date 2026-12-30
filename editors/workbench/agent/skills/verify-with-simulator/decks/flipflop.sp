* A latch, a flip-flop, a divider, a counter: what the output does for each edge of the clock
* Claims for a divider by two: one period at the output for two of the clock, and it changes at the rising edge only.
* Measure late edges: the first ones depend on the state in which the simulator starts. For a flip-flop with a data
* input, change the data at the edge that does not count, and find the output before and after the one that counts.
.include 'div2.sp'
.param tb_vdd=1.2 tb_per=1n
.option post=1 probe

vvdd vdd 0 tb_vdd
vck ck 0 pulse(0 tb_vdd 0.2n 20p 20p 'tb_per/2-20p' tb_per)
xdut ck out vdd 0 div2
cload out 0 5f

.tran 1p 20n
.probe tran v(ck) v(out) v(xdut.m) v(xdut.q)
.meas tran per_out trig v(out) val='tb_vdd/2' rise=3 targ v(out) val='tb_vdd/2' rise=4
.meas tran ratio param='per_out/tb_per'
.meas tran t_ck_q trig v(ck) val='tb_vdd/2' rise=8 targ v(out) val='tb_vdd/2' cross=1 td=7.1n
.meas tran vhigh max v(out) from=10n to=20n
.meas tran vlow min v(out) from=10n to=20n
.end
