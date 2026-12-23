* point_dc_temp_of_param: `.dc temp` in a deck with a parameter `temp` that a resistor uses
.param temp=5
v1 a 0 1
r1 a 0 'temp*1k'
r2 a 0 1k tc1=0.01
.dc temp 25 75 50
.op
.print dc i(r1) i(r2)
.end
