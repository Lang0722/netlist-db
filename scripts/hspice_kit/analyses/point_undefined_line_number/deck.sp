* point_undefined_line_number: a number of another analysis line reads it
v1 a 0 1
r1 a 0 1k
.dc k 1 2 1
.tran 1n 'k*2n'
.print tran i(r1)
.end
