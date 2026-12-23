* data_alter_only: a `.data` block in the `.alter` block, and its `.dc` line
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.op
.alter
.data d1 k
3
4
.enddata
.dc data=d1
.print dc i(r1)
.end
