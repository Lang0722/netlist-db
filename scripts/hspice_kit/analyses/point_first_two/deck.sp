* point_first_two: a `.dc` from 3, then a `.tran` from 7
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k 3 5 1
.tran 1n 2n sweep k 7 8 1
.op
.print dc i(r1)
.print tran i(r1)
.end
