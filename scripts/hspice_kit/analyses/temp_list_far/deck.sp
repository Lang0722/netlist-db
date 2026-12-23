* temp_list_far: `.temp 25 50 25`, with a sweep to show the runs
v1 a 0 1
r1 a 0 1k
v2 b 0 'temper'
r2 b 0 1k
.temp 25 50 25
.dc v1 1 1 1
.print dc v(b)
.end
