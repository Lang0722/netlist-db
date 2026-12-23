* data_no_enddata_body: the same in a body, ended by `.ends`
.param k=1
.subckt s p
r1 p 0 'k*1k'
.data d1 k
1
2
.ends
v1 a 0 1
x1 a s
.dc data=d1
.print dc i(v1)
.end
