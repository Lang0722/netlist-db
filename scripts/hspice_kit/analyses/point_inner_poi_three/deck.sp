* point_inner_poi_three: the values of an inner `poi` at three outer points
.param k=1 q=1
v1 a 0 1
r1 a 0 'q*1k'
.dc q poi 3 'k' 'k*2' 'k*5' sweep k 1 3 1
.op
.print dc i(r1)
.end
