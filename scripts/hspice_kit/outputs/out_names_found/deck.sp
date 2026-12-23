* out_names_found: names that an output finds: x1.n is a node of the top level too, xz has no ground and no vcc
.global vcc
v1 a 0 1
v2 x1.n 0 3
r1 a b 1k
r2 b 0 1k
r3 vcc a 1k
r4 vcc 0 1k
r5 c 0 1k
.connect b c
X1 a s
Xy a s
Xz a b w
.subckt s P
r6 p n 1k
r7 n gnd 1k
X2 n t
.ends
.subckt t q
r8 q in 1k
r9 in 0 1k
.ends
.subckt w p r
r10 p m.k 1k
r11 m.k r 1k
.ends
.tran 1n 2n
.print tran v(x1.n) v(xy.n) V(XY.X2.IN) v(xy.p) v(xy.x2.q) v(xz.m.k)
.print tran v(a,xy.n) v(0) v(gnd) v(xy.0) v(xz.0) v(xy.vcc) v(b)
.print tran i(r1) i(xy.r6) I(XY.X2.R8) isub(xy.p) isub(XY.x2.q) p(xy) p(xy.r6)
.print tran v(xy.*) i(xy.x?.*)
.end
