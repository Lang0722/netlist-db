* A level shifter: does the output follow the input, on the supply of the other side, and does any current stay
* Claims: out follows in and reaches the high supply, whatever state it starts in, and takes no current at rest.
* The cross-coupled pair keeps its state, so one copy can look right and be stuck. Here are two: one starts in the state
* that fits the input, the other one in the wrong one. If out of a copy never moves, the pull-down devices are too weak
* against the pair: find the voltage of n1 and n2, and how wide they have to be in a copy of the cell.
* Then the hard case: the low supply 10 % down, the high one 10 % up, and the corner with slow NMOS and fast PMOS.
.include 'level_shifter.sp'
.param tb_vdd=0.8 tb_vddh=1.8
.option post=1 probe

vvdd vdd 0 tb_vdd
vright vddh_right 0 tb_vddh
vwrong vddh_wrong 0 tb_vddh
vin in 0 pulse(0 tb_vdd 10n 50p 50p 9.95n 20n)
xright in out_right vdd vddh_right 0 level_shifter
xwrong in out_wrong vdd vddh_wrong 0 level_shifter
cright out_right 0 20f
cwrong out_wrong 0 20f
.ic v(xright.n1)=tb_vddh v(xright.n2)=0 v(xwrong.n1)=0 v(xwrong.n2)=tb_vddh

.tran 10p 40n
.probe tran v(in) v(out_right) v(out_wrong) v(xright.n1) v(xright.n2) v(xwrong.n1) v(xwrong.n2) i(vright) i(vwrong)
.meas tran low_right find v(out_right) at=29n
.meas tran high_right find v(out_right) at=39n
.meas tran low_wrong find v(out_wrong) at=29n
.meas tran high_wrong find v(out_wrong) at=39n
* at rest: the mean of a stretch, since the current of one moment can still ring
.meas tran i_low avg i(vright) from=25n to=29n
.meas tran i_high avg i(vright) from=35n to=39n
.meas tran t_rise trig v(in) val='tb_vdd/2' rise=2 targ v(out_right) val='tb_vddh/2' rise=2
.meas tran t_fall trig v(in) val='tb_vdd/2' fall=1 targ v(out_right) val='tb_vddh/2' fall=1
.end
