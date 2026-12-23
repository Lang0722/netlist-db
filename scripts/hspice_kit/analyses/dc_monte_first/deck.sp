* dc_monte_first: `.dc monte=2`
.param k=agauss(1,0.1,1)
v1 a 0 1
r1 a 0 'k*1k'
.dc monte=2
.print dc i(r1)
.end
