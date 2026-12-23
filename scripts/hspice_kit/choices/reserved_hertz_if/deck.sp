* reserved_hertz_if: a condition reads a parameter `hertz`
.param hertz=5
v1 a 0 1
.if (hertz==5)
r1 a 0 1k
.else
r1 a 0 2k
.endif
.op
.end
