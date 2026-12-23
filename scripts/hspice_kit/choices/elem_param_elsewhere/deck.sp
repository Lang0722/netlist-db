* an element reads a parameter that only another subckt defines
.subckt other a b wx=2k
r1 a b wx
.ends
.subckt cell a b
r1 a b 'wx*2'
.ends
xo 1 0 other
xc 1 0 cell
v1 1 0 1
.op
.end
