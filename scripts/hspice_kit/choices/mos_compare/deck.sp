* mos_compare: `w=2<3` on an `M` line, beside `w=2`
.model nch nmos level=1
v1 a 0 1
m1 a a 0 0 nch l=1u w=2<3
m2 a a 0 0 nch l=1u w=2
m3 a a 0 0 nch l=1u w=1
.op
.end
