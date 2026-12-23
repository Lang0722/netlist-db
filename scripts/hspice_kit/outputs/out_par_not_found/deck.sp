* out_par_not_found: names that an expression does not find, each beside v(a)
v1 a 0 1
r1 a 0 1k
.tran 1n 2n
.print tran v(a) par('v(a)*nosuch')
.print tran v(a) par('v(nosuch)*2')
.print tran v(a) par('i(nosuch)*2')
.print tran v(a) par('v(a)*lx7(nosuch)')
.print tran v(a) par('power*2')
.print tran v(a) par('vm(a)*2')
.print tran v(a) par('p(nosuch)*2')
.print tran v(a) par('isub(r1.p)*2')
.print tran v(a) par('gmo(x1)*2')
x1 a s
.subckt s p
r2 p 0 1k
.ends
.end
