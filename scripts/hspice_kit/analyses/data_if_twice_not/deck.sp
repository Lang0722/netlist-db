* data_if_twice_not: a `.data` block, and one of the same name in an `.if` branch that is not taken
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.data d1 k
1
2
.enddata
.if (k==2)
.data d1 k
3
4
.enddata
.endif
.dc data=d1
.print dc i(r1)
.end
