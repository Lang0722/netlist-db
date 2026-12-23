* dc_temp: the temperature
v1 a 0 1
r1 a 0 1k tc1=0.01
r2 b 0 1k
v2 b 0 'temper'
.dc temp 25 75 50
.print dc i(v1) v(b)
.end
