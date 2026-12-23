* ac_data_no_hertz: `.ac data=` with no column `hertz`
.param k=1
v1 a 0 ac 1
r1 a b 'k*1k'
c1 b 0 1n
.data d1 k
1
2
.enddata
.ac data=d1
.print ac vm(b)
.end
