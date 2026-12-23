* point_uic_temp: `uic` and a sweep of the temperature
v1 a 0 1
r1 a b 1k tc1=0.01
c1 b 0 1p
.tran 0.1n 0.2n uic sweep temp 25 75 50
.print tran v(b)
.end
