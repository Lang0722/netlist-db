* pn_used: a resistor that reads a .param name with no value
.param b=2k
.param a
v1 1 0 1
rb 1 0 b
ra 1 0 'a+1k'
.op
.end
