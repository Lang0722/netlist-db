* hier_lumpcap_ac: XB0/mid (total 1n, its C 3 x 1p) is not expanded (a *|I record names XB0/X9/RA): is a capacitor written on mid, and of which value? vm(out) at 10k: no C 5.0e-4, 3p 4.9e-4, 1n 1.6e-5
.option sim_dspf="top top.dspf"
.option sim_dspf_rail=on
.subckt cell A Y
RA A mid 1meg
RB mid Y 1meg
.ends
.subckt top IN OUT VSS
XB0 IN OUT cell
.ends
xtop in out 0 top
rl out 0 1k
vin in 0 dc 0 ac 1
.ac dec 1 10k 10k
.print ac vm(out)
.meas ac vout find vm(out) at=10k
.end
