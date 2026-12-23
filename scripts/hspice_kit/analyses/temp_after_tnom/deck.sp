* temp_after_tnom: `.option tnom` and no `.temp`, with a sweep of `temp`
v1 a 0 1
r1 a 0 1k
v2 b 0 'temper'
r2 b 0 1k
.option tnom=30
.dc temp 25 75 50
.print dc v(b)
.end
