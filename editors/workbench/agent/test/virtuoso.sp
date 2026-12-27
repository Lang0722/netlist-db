** Generated for: hspiceD
** Generated on: Mar  3 10:12:45 2025
** Design library name: comp_lib
** Design cell name: tb_comp
** Design view name: schematic
.GLOBAL vdd! gnd!


.TRAN 10e-12 20e-9 START=0.0

.OP

.TEMP 25.0
.OPTION
+    ARTIST=2
+    INGOLD=2
+    PARHIER=LOCAL
+    PSF=2

.MODEL nch NMOS LEVEL=54
.MODEL pch PMOS LEVEL=54

** Library name: comp_lib
** Cell name: inv
** View name: schematic
.subckt inv a y
mm1 y a vdd! vdd! pch l=30e-9 w=600e-9 m=1
mm0 y a gnd! gnd! nch l=30e-9 w=300e-9 m=1
.ends inv
** End of subcircuit definition.

** Library name: comp_lib
** Cell name: strongarm
** View name: schematic
.subckt strongarm clk inn inp outn outp
mm7 net1 clk gnd! gnd! nch l=30e-9 w=4e-6 m=2
mm1 net3 inp net1 gnd! nch l=60e-9 w=6e-6 m=2
mm0 net4 inn net1 gnd! nch l=60e-9 w=6e-6 m=1
mm3 outn outp net3 gnd! nch l=30e-9 w=2e-6 m=1
mm2 outp outn net4 gnd! nch l=30e-9 w=2e-6 m=1
mm5 outn outp vdd! vdd! pch l=30e-9 w=2e-6 m=1
mm4 outp outn vdd! vdd! pch l=30e-9 w=2e-6 m=1
mm9 outn clk vdd! vdd! pch l=30e-9 w=1e-6 m=1
mm8 outp clk vdd! vdd! pch l=30e-9 w=1e-6 m=1
.ends strongarm
** End of subcircuit definition.

** Library name: comp_lib
** Cell name: tb_comp
** View name: schematic
xi0 clk vin vip net10 net11 strongarm
xi1<0> net10 q<0> inv
xi1<1> net11 q<1> inv
c0 q<0> gnd! 5e-15
c1 q<1> gnd! 5e-15
v3 vdd! 0 DC=900e-3
v2 gnd! 0 DC=0
v1 clk 0 PULSE 0 900e-3 1e-9 20e-12 20e-12 480e-12 1e-9
v0 vip vin DC=1e-3
v4 vin 0 DC=500e-3
.END
