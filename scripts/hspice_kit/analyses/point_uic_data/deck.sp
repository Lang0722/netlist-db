* point_uic_data: `uic` and `sweep data=`
.param k=1
v1 a 0 1
r1 a b 'k*1k'
c1 b 0 1p
.data d1 k
1
2
.enddata
.tran 0.1n 0.2n uic sweep data=d1
.print tran v(b)
.end
