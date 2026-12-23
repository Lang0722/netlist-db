* dc_resistor_value: the value of a resistor, `r1(r)`
v1 a 0 1
r1 a 0 1k
.dc r1(r) 1k 2k 1k
.print dc i(v1)
.end
