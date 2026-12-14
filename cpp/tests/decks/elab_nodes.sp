* the nodes of a hierarchy: ground names, global nodes, ports and nodes inside
.global vdd VBB
.model nch nmos level=54
.model pch pmos level=54

* `vdd` is global; `gnd` and `0` are the ground; `mid` is inside each instance
.subckt inv in out
Mn out in gnd GND nch l=0.1u w=1u
Mp out in VDD vdd pch l=0.1u w=2u
Rx out MID 1k
Cx mid 0 1f
.ends

* two levels: the inside node `n1` of each instance of `buf`
.subckt buf a y
X1 a n1 inv
X2 N1 y inv
.ends

* a port named as a global node is the port, not the global node
.subckt local_vdd in out vdd
Mp out in vdd vdd pch l=0.1u w=2u
Rb out vbb 1k
.ends

* a port named as the ground stays the ground
.subckt bad_gnd in gnd
R1 in gnd 1
.ends

* `m` on the X lines: the product goes down
.subckt cell a
R1 a 0 1k m=2
.ends
.subckt row a
Xc a cell m=3
.ends

Vdd vdd 0 1.8
Vbb vbb 0 -0.5
Xb1 in out1 buf
Xb2 OUT1 out2 buf
Xl out2 out3 vreg local_vdd
Xg1 out3 0 bad_gnd
Xg2 out3 vss bad_gnd
Xr out3 row m=5
Rg1 out3 ground 1k
Rg2 out3 gnd! 1k
Rg3 Out3 GND 1k
.end
