* point_inner_reads_temper: the stop of the inner loop reads `temper`, which the outer loop changes
.param q=1
v1 a 0 1
r1 a 0 'q*1k'
.dc q 1 'temper/25' 1 sweep temp 25 75 50
.op
.print dc i(r1)
.end
