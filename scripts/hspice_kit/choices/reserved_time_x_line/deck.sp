* reserved_time_x_line: an X line passes `time`, which the subckt does not have
.subckt s p
r1 p 0 'time*1k+1k'
.ends
v1 a 0 1
x1 a s time=5
.op
.end
