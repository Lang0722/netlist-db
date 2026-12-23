* dc_two_monte: two variables, then `sweep monte=2`
.param k=agauss(1,0.1,1)
v1 a 0 1
r1 a 0 'k*1k'
v2 b 0 1
r2 b 0 1k
.dc v1 1 2 1 v2 5 6 1 sweep monte=2
.print dc i(r1) v(b)
.end
