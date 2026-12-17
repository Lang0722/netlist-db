* the DSPF is the netlist of top (included)
.model nch nmos level=1
.model pch pmos level=1
.include 'top.dspf'
xtop in out vdd 0 top
vdd vdd 0 1
vin in 0 0.5
rload out 0 1meg
.op
.end
