* temp_with_dc_temp: `.temp 75` and `.dc temp 25 50 25`
v1 a 0 1
r1 a 0 1k tc1=0.01
.temp 75
.dc temp 25 50 25
.print dc i(r1)
.end
