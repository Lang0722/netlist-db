* dc_monte_key: a key after the runs: `monte=2 foo=3`
.param k=agauss(1,0.1,1)
v1 a 0 1
r1 a 0 'k*1k'
.dc v1 1 1 1 sweep monte=2 foo=3
.print dc i(r1)
.end
