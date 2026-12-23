* out_in_a_body: outputs and measures in a body with two instances
.subckt s p q
r1 p n 1k
r2 n q 1k
.print tran v(n) i(r1)
.meas tran m1 max v(n)
.ends
v1 a 0 1
v2 b 0 2
x1 a 0 s
x2 b 0 s
.tran 1n 2n
.print tran v(a)
.end
