* hier_scope_x_dropped: hier_scope_twice_ac with the instances xa (out) and xtop (out2): does the scope top name the instance xtop (its name without the X)? XB0/mid (a 1 Mohm series resistor) with the scope top used twice (xtop, xtop2): which instances get it? vm(out) at 10k 0.333 without it, 1.0e-3 with it
.option sim_dspf="top top.dspf"
.option sim_dspf_rail=on
.subckt cell A Y
RA A mid 1k
RB mid Y 1k
.ends
.subckt top IN OUT VSS
XB0 IN OUT cell
.ends
xa in out 0 top
xtop in out2 0 top
rl out 0 1k
rl2 out2 0 1k
vin in 0 dc 0 ac 1
.ac dec 1 10k 10k
.meas ac vout find vm(out) at=10k
.meas ac vout2 find vm(out2) at=10k
.end
