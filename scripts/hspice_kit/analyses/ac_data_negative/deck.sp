* ac_data_negative: `.ac data=` with a frequency below 0
v1 a 0 ac 1
r1 a b 1k
c1 b 0 1n
.data d1 hertz
-2k
1k
.enddata
.ac data=d1
.print ac vm(b)
.end
