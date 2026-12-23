* monte_zero: `monte=0`
.param k=agauss(1,0.1,1)
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=0
.print dc i(r1)
.end
