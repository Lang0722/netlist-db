* out_par_no_element: a value of an element, with a name that is no element
v1 a 0 1
r1 a 0 1k
.tran 1n 2n
.print tran v(a) par('gmo(nosuch)*2')
.end
