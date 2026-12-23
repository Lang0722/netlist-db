* reserved_hertz_default: a subckt has a parameter `hertz`
.subckt s p hertz=2
r1 p 0 'hertz*1k+1k'
.ends
v1 a 0 1
x1 a s hertz=3
.op
.end
