* dc_source_name_param: a source and a parameter of one name, in a `.data` block
.param v1=5
v1 a 0 1
r1 a 0 'v1*1k'
.data d1 v1
1
2
.enddata
.dc data=d1
.print dc v(a) i(r1)
.end
