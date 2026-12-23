* reserved_temper_body: a `.param temper` in the body of a subckt
.subckt s p
.param temper=2
r1 p 0 'temper*1k'
.ends
v1 a 0 1
x1 a s
.op
.end
