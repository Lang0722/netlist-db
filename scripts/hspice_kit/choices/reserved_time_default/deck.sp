* reserved_time_default: a subckt has a parameter `time`
.subckt s p time=2
r1 p 0 'time*1k+1k'
.ends
v1 a 0 1
x1 a s
.op
.end
