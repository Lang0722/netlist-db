* point_dc_temper_read: a value reads `temper`, which a `.dc` line names
v1 a 0 1
r1 a 0 'temper*1k'
r2 a 0 1k tc1=0.01
.dc temper 25 75 50
.op
.print dc i(r1) i(r2)
.end
