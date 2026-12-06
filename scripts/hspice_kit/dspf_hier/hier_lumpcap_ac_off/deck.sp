* hier_lumpcap_ac_off: hier_lumpcap_ac with .option sim_dspf_lumpcaps=off
.option sim_dspf="top top.dspf"
.option sim_dspf_rail=on
.option sim_dspf_lumpcaps=off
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
