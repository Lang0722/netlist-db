* out_par_names: names that an expression finds
.model nch nmos level=1 vto=0.4
.param k=3 f(x)='x*2'
v1 d 0 pwl(0 0 10n 1)
v2 g 0 1
m1 d g 0 0 nch w=1u l=1u
x1 g s
.subckt s p
r1 p 0 1k
.ends
.tran 1n 10n
.print tran v(d) par('lx7(m1)*2') par('gmo(m1)*2') par('p(x1.r1)+isub(x1.p)')
.print tran par('y*2') par('f(v(d))+k') par('time*1e9') par('k')
.print tran y=par('v(d)*3') k=par('v(d)')
.end
