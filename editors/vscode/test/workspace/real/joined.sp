* joined lines
.param half='1.8/2'
.subckt inv a y
r1 a y \
  'half*1k'
.ends
x1 in out \
  inv
r9 a b 1k \
 extra
r2 in 0 'half*2k'
.end
