** Generated for: hspiceD
** Design library name: io_lib
** Design cell name: io_cell
** Design view name: schematic

.PARAM vcore=0.8 vio=1.8

.TEMP 25.0
.OPTION
+    ARTIST=2
+    INGOLD=2
+    PARHIER=LOCAL
+    PSF=2

.MODEL nch NMOS LEVEL=1 VTO=0.40 KP=300u LAMBDA=0.1 TOX=4n
.MODEL pch PMOS LEVEL=1 VTO=-0.40 KP=100u LAMBDA=0.1 TOX=4n

** Library name: io_lib
** Cell name: level_shifter
** View name: schematic
.subckt level_shifter in out vdd vddh vss
mm7 inb in vss vss nch l=100e-9 w=1e-6
mm6 inb in vdd vdd pch l=100e-9 w=3e-6
mm3 n1 in vss vss nch l=180e-9 w=2e-6
mm2 n2 inb vss vss nch l=180e-9 w=2e-6
mm1 n1 n2 vddh vddh pch l=180e-9 w=500e-9
mm0 n2 n1 vddh vddh pch l=180e-9 w=500e-9
mm5 out n1 vss vss nch l=180e-9 w=2e-6
mm4 out n1 vddh vddh pch l=180e-9 w=6e-6
.ends level_shifter
** End of subcircuit definition.

** Library name: io_lib
** Cell name: io_cell
** View name: schematic
xi2 din pad vdd vddh 0 level_shifter
c0 pad 0 20e-15
v2 vddh 0 DC=vio
v1 vdd 0 DC=vcore
v0 din 0 PULSE 0 vcore 1e-9 50e-12 50e-12 5e-9 10e-9
.TRAN 10e-12 20e-9
.END
