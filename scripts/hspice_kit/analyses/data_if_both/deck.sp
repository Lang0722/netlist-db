* data_if_both: a `.data` block in each branch of an `.if`
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.if (k==2)
.data d1 k
1
2
.enddata
.else
.data d1 k
3
4
.enddata
.endif
.dc data=d1
.print dc i(r1)
.end
