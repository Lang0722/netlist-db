* point_tc: `tc1` that reads the parameter, at a temperature of 125
.param k=0
.temp 125
v1 a 0 1
r1 a 0 1k tc1='k'
.dc k 0 0.01 0.01
.print dc i(r1)
.end
