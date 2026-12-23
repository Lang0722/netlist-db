* dc_resistor: a resistor, `r1`
v1 a 0 1
r1 a 0 1k
.dc r1 1k 2k 1k
.print dc i(v1)
.end
