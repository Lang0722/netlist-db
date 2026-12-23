* out_names_not_found: names that an output does not find, each beside v(a)
v1 a 0 1
r1 a b 1k
r2 b 0 1k
r5 c 0 1k
.connect b c
xy a s
.subckt s P
r6 p n 1k
r7 n gnd 1k
.ends
.tran 1n 2n
.print tran v(a) v(nosuch)
.print tran v(a) v(xy.nosuch)
.print tran v(a) v(xy:n)
.print tran v(a) v(xy/n)
.print tran v(a) v(xy.gnd)
.print tran v(a) v(c)
.print tran v(a) v(r1)
.print tran v(a) v(xy)
.print tran v(a) v(b,nosuch)
.print tran v(a) i(nosuch)
.print tran v(a) i(xy.nosuch)
.print tran v(a) i(a)
.print tran v(a) i(xy)
.print tran v(a) isub(xy)
.print tran v(a) isub(xy.n)
.print tran v(a) v(no*)
.print tran v(a) vm(b)
.print tran v(a) idb(r1)
.end
