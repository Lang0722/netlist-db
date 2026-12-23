* point_ic_element: `ic=` of a capacitor that reads the parameter of the sweep
.param k=0.2
v1 a 0 1
r1 a b 1k
c1 b 0 1p ic='k'
.tran 0.1n 0.3n uic sweep k 0.2 0.6 0.4
.print tran v(b)
.end
