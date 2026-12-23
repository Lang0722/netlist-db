* point_undefined_resistor_name: the name is that of a resistor, and a value reads it
v1 a 0 1
r1 a 0 1k
r2 a 0 'r1*1k+1k'
.dc r1 1 2 1
.op
.print dc i(r1) i(r2)
.end
