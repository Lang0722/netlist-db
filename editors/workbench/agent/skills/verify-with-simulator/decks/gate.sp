* A logic gate, a multiplexer, a decoder: the output for each input, the levels, the delay
* Claims for a NAND: y is low only when a and b are high, it reaches both supplies, and it takes no current at rest.
* Each input has twice the period of the one before, so every combination comes once: 00 10 01 11.
.include 'nand2.sp'
.param tb_vdd=1.2
.option post=1 probe

vvdd vdd 0 tb_vdd
va a 0 pulse(0 tb_vdd 10n 20p 20p 9.98n 20n)
vb b 0 pulse(0 tb_vdd 20n 20p 20p 19.98n 40n)
xdut a b y vdd 0 nand2
cload y 0 5f

.tran 10p 40n
.probe tran v(a) v(b) v(y) i(vvdd)
* the output at the end of each slot, and the mean current of the supply before that: the one of a moment can still ring
.meas tran y_00 find v(y) at=9n
.meas tran y_10 find v(y) at=19n
.meas tran y_01 find v(y) at=29n
.meas tran y_11 find v(y) at=39n
.meas tran i_00 avg i(vvdd) from=7n to=9.5n
.meas tran i_10 avg i(vvdd) from=17n to=19.5n
.meas tran i_01 avg i(vvdd) from=27n to=29.5n
.meas tran i_11 avg i(vvdd) from=37n to=39.5n
* the one edge that makes y fall: a rises while b is high
.meas tran t_fall trig v(a) val='tb_vdd/2' rise=2 targ v(y) val='tb_vdd/2' fall=1 td=30n
.end
