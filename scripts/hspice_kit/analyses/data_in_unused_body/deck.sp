* data_in_unused_body: a `.data` block in the body of a subckt that no line calls
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.subckt s p
r9 p 0 1k
.data d1 k
1
2
.enddata
.ends
.dc data=d1
.print dc i(r1)
.end
