* data_star_in_row: a `*` in the middle of a row
.param k=1 q=1
v1 a 0 1
r1 a 0 'k*q*1k'
.data d1 k q
1 * 2
3 4
.enddata
.dc data=d1
.print dc i(r1)
.end
