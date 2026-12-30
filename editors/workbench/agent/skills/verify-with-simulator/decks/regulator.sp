* A regulator, a reference: does the output follow what it is made from, and what start, load and line do to it
* Claims for this one: vout is twice vref, because r1 and r2 are equal; 1 mA of load moves it by less than 5 mV.
* One run: the supply comes up (0 to 5u), no load, 1 mA of load (20u to 40u), no load, the reference rises by 10 % (60u).
* slope is the measurement that nothing can fake: an output that only stands near the right value has a slope of 0.
.include 'ldo.sp'
.param tb_vin=1.8 tb_vref=0.6
.option post=1 probe

vvin vin 0 pwl(0 0 5u tb_vin)
vvref vref 0 pwl(0 tb_vref 60u tb_vref 60.1u '1.1*tb_vref')
vpd pd 0 0
xdut vin vout vref pd 0 ldo
cout vout 0 1n
iload vout 0 pwl(0 0 20u 0 20.01u 1m 40u 1m 40.01u 0)

.tran 10n 100u
.probe tran v(vin) v(vref) v(vout) v(xdut.gate) v(xdut.vfb)
.meas tran v_no_load find v(vout) at=19u
.meas tran v_load find v(vout) at=39u
.meas tran dip min v(vout) from=20u to=39u
.meas tran peak max v(vout) from=40u to=59u
.meas tran v_ref_up find v(vout) at=99u
.meas tran v_ref find v(vout) at=59u
.meas tran slope param='(v_ref_up-v_ref)/(0.1*tb_vref)'
.end
