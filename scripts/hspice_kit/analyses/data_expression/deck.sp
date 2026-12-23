* data_expression: rows of `.data` with a parameter and an expression
.param n=3
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
n
'n*2'
.enddata
.dc data=d1
.print dc i(r1)
.end
