* dc_monte: `sweep monte=2`
.param k=agauss(1,0.1,1)
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 2 1 sweep monte=2
.print dc i(v1)
.end
