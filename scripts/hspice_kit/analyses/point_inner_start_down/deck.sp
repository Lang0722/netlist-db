* point_inner_start_down: the first outer point is not the value of the netlist
.param k=5 q=1
v1 a 0 1
r1 a 0 'q*1k'
.dc q 'k' 10 5 sweep k 1 3 1
.op
.print dc i(r1)
.end
