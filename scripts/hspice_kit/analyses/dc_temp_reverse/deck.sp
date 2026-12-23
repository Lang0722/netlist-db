* dc_temp_reverse: the temperature from 75 to 25 in steps of 50
v1 a 0 1
r1 a 0 1k tc1=0.01
.dc temp 75 25 50
.print dc i(r1)
.end
