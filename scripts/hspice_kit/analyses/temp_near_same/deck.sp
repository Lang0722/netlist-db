* temp_near_same: `.temp 50 50.0000001`
v1 a 0 1
r1 a 0 1k
v2 b 0 'temper'
r2 b 0 1k
.temp 50 50.0000001
.dc v1 1 1 1
.print dc v(b)
.end
