* dc_two_temp: two variables, then `sweep temp`
v1 a 0 1
r1 a 0 1k tc1=0.01
v2 b 0 'temper'
r2 b 0 1k
.dc v1 1 2 1 v2 5 6 1 sweep temp 25 50 25
.print dc i(r1) v(b)
.end
