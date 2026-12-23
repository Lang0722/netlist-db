* temp_in_body: `.temp` in the body of a subckt
.subckt s a
r1 a 0 1k tc1=0.01
.temp 75
.ends
v1 a 0 1
x1 a s
.op
.end
