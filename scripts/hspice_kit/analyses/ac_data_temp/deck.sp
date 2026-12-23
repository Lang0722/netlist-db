* ac_data_temp: `.ac data=` with `temp` as the second column
v1 a 0 ac 1
r1 a b 1k tc1=0.01
r2 b 0 1k
.data d1 hertz temp
1k 25
2k 75
.enddata
.ac data=d1
.print ac vm(b)
.end
