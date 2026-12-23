* reserved_temper_x_line: an X line passes `temper`, which the subckt does not have
.subckt s p
r1 p 0 'temper*1k+1k'
.ends
v1 a 0 1
x1 a s temper=5
.op
.end
