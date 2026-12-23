* dc_temp_keyword: the word `temper` as the second variable
v1 a 0 1
r1 a 0 1k tc1=0.01
.dc v1 1 1 1 temp 25 75 50
.print dc i(r1)
.end
