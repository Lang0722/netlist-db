* data_alter: a `.data` block, and one of the same name in the `.alter` block
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
2
.enddata
.dc data=d1
.print dc i(r1)
.alter
.data d1 k
3
4
.enddata
.end
