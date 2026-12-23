* data_dataform: `dataform` and an expression in a row
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.param p=2
.data d1 k dataform
1
'p*2'
.enddata
.dc data=d1
.print dc i(r1)
.end
