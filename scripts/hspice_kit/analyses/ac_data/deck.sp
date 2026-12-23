* ac_data: `data=` with the column `hertz`
v1 a 0 dc 0 ac 1
r1 a b 1k
c1 b 0 1p
.data d1 hertz
1k
5k
.enddata
.ac data=d1
.print ac vm(b)
.end
