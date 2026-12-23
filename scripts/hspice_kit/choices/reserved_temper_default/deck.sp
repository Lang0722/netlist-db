* reserved_temper_default: a subckt has a parameter with the name `temper`
.subckt s p temper=2
r1 p 0 'temper*1k'
.ends
v1 a 0 1
x1 a s
.op
.end
