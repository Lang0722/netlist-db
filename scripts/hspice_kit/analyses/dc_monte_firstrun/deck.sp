* dc_monte_firstrun: `sweep monte=2 firstrun=3`
.param k=agauss(1,0.1,3)
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=2 firstrun=3
.print dc i(r1)
.end
