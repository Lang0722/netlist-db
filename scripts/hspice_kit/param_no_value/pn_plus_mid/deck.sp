* pn_plus_mid: a + in the middle of a .param line, before a name
.param b=2k c=3k
.param x = b + c
v1 1 0 1
rb 1 0 b
rc 1 0 c
rx 1 0 x
.op
.end
