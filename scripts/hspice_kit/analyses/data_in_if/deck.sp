* data_in_if: a `.data` block in an `.if` branch that is taken
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.if (k==1)
.data d1 k
1
2
.enddata
.endif
.dc data=d1
.print dc i(r1)
.end
