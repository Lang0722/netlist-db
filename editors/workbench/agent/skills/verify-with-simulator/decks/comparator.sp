* A clocked comparator, a sense amplifier: does the sign of the input decide, how fast, and does it forget the last decision
* Claims for this one: outp ends high when inp is above inn, both outputs are high while clk is low.
* The sign changes for each decision: the hard case is a small difference after a decision the other way.
.include 'strongarm.sp'
.param tb_vdd=0.9 tb_vcm=0.5 tb_diff=10m
.option post=1 probe

vvdd vdd! 0 tb_vdd
vclk clk 0 pulse(0 tb_vdd 1n 20p 20p 0.98n 2n)
* inp - inn is +, -, +, - tb_diff in the cycles 1 to 4, and changes while clk is low
vinn inn 0 tb_vcm
vinp inp 0 pulse('tb_vcm+tb_diff' 'tb_vcm-tb_diff' 2.5n 20p 20p 1.98n 4n)
xdut clk inn inp outn outp strongarm
cn outn 0 2f
cp outp 0 2f

.tran 1p 9n
.probe tran v(clk) v(inp) v(inn) v(outp) v(outn)
.meas tran d1 find par('v(outp)-v(outn)') at=1.9n
.meas tran d2 find par('v(outp)-v(outn)') at=3.9n
.meas tran d3 find par('v(outp)-v(outn)') at=5.9n
.meas tran d4 find par('v(outp)-v(outn)') at=7.9n
.meas tran reset_p find v(outp) at=4.9n
.meas tran reset_n find v(outn) at=4.9n
.meas tran t_decide trig v(clk) val='tb_vdd/2' rise=1 targ v(outn) val='tb_vdd/2' fall=1
.end
