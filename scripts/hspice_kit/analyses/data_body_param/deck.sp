* data_body_param: a `.data` block in a body, whose rows read a parameter of the body
.param k=1
v1 a 0 1
r1 a 0 'k*1k'
.subckt s p
r9 p 0 1k
.param p=3
.data d1 k dataform
1
p
.enddata
.ends
x1 a s
.dc data=d1
.print dc i(r1)
.end
