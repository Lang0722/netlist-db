* point_temper_passed: `temper` through a value of an X line
.subckt s p w=1
r1 p 0 'w'
.ends
v1 a 0 1
x1 a s w='temper*10'
.dc temp 25 75 50
.print dc i(x1.r1)
.end
