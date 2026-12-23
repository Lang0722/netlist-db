* point_first_dec_down: `dec 2 100 1`: from 1 or from 100
v1 a 0 1
r1 a 0 'k*1k+1k'
.dc k dec 2 100 1
.op
.print dc i(r1)
.end
