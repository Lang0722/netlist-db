* sweep_param_temp: a parameter named `temp`
.param temp=5
v1 a 0 1
r1 a 0 'temp*1k'
v2 b 0 'temper'
r2 b 0 1k
.dc temp 1 2 1
.print dc i(r1) v(b)
.end
