* An amplifier: which input inverts, gain, bandwidth, phase margin, the range in which it follows
* Claims for this one: out falls when inn rises, the gain is above 40 dB, all devices are saturated at the operating point.
* lfb closes the loop for DC, so that the output finds its place, and opens it for AC; cfb puts inn on ground for AC.
* If inn were not the inverting input, the output would stand at a supply: look at .op first, and swap the inputs then.
.include 'error_amp.sp'
.param tb_vdd=1.8 tb_vcm=0.6
.option post=1 probe

vvdd vdd 0 tb_vdd
* bias as in the circuit: the voltage of its operating point, or better the bias cell itself
vvbn vbn 0 0.615
vpd pd 0 0
vinp inp 0 dc=tb_vcm ac=1
xdut inp inn out vbn pd vdd 0 error_amp
cload out 0 1p
lfb out inn 1g
cfb inn 0 1g

.op
.ac dec 20 1 10g
.probe ac vdb(out) vp(out)
.meas ac gain_db find vdb(out) at=10
.meas ac f_3db when vdb(out)='gain_db-3' fall=1
.meas ac f_unity when vdb(out)=0 fall=1
.meas ac phase find vp(out) when vdb(out)=0 fall=1
* (the phase begins at 0 and falls. Above 0 it has gone on from -180 at 180: the margin is negative, and the closed loop oscillates)
.meas ac margin param='phase > 0 ? phase-180 : phase+180'

* the same loop is a buffer: from which input to which one does out follow inp, to 10 mV
.dc tb_vcm 0 1.8 0.02
.probe dc v(inp) v(out)
.meas dc from_v when v(out)='v(inp)+10m' cross=1
.meas dc to_v when v(out)='v(inp)-10m' cross=1
.end
