* dc_monte_list_range: `sweep monte=list(1:2 4)`
.param k=agauss(1,0.1,3)
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=list(1:2 4)
.print dc i(r1)
.end
