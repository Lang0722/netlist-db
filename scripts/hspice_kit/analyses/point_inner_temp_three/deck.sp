* point_inner_temp_three: the stop of an inner temperature loop reads the parameter of the outer loop, at three points
.param k=1
v1 a 0 1
r1 a 0 'k*1k' tc1=0.01
.dc temp 25 '25+k*50' 50 sweep k 1 3 1
.op
.print dc i(r1)
.end
