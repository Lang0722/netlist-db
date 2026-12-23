* ac_data_second: `hertz` as the second column
.param k=1
v1 a 0 ac 1
r1 a b 'k*1k'
c1 b 0 1n
.data d1 k hertz
1 100k
2 200k
.enddata
.ac data=d1
.print ac vm(b)
.end
