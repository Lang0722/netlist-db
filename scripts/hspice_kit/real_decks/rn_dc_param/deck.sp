* rn_dc_param: the word `param` before the variable of `.dc`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.dc param k 1 2 1
.print dc i(v1)
.end
