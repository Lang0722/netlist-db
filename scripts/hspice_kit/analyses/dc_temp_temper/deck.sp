* dc_temp_temper: `temper` in a value while `.dc temp` runs
.param j='temper*2'
v1 a 0 1
r1 a 0 'temper*1k'
r2 a 0 'j*1k'
.dc temp 25 75 50
.print dc i(r1) i(r2)
.end
