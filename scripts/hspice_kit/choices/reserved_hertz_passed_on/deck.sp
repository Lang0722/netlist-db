* reserved_hertz_passed_on: an X line passes a value that reads a parameter `hertz`
.param hertz=5
.subckt s p k=1
r1 p 0 'k*1k+1k'
.ends
v1 a 0 1
x1 a s k='hertz+1'
.op
.end
