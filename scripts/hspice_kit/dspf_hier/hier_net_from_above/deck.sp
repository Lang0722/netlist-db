* hier_net_from_above: *|NET IN of the scope, whose *|I pin is two levels down (XB0/XI0/RA:A, the net A of xb0 and of xb0.xi0)
.option sim_dspf="top top.dspf"
.option sim_dspf_rail=on
.option node
.model nch nmos level=1
.model pch pmos level=1
.subckt inv A Y VDD VSS
RA A ai 1
MN1 Y ai VSS VSS nch W=1u L=0.1u
MP1 Y ai VDD VDD pch W=2u L=0.1u
.ends
.subckt buf A Y VDD VSS
XI0 A mid VDD VSS inv
XI1 mid Y VDD VSS inv
.ends
.subckt top IN OUT VDD VSS
XB0 IN n1 VDD VSS buf
XB1 n1 OUT VDD VSS buf
.ends
xtop in out vdd 0 top
vdd vdd 0 1
vin in 0 0.5
rload out 0 1meg
.op
.end
