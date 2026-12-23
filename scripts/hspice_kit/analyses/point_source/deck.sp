* point_source: the DC value of a source reads the parameter of the sweep
.param k=1
v1 a 0 dc='k'
r1 a 0 1k
.dc k 1 3 1
.print dc i(r1)
.end
