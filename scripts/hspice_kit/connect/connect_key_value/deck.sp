* connect_key_value: a .connect with a key=value (.connect a=b)
.option node
v1 a 0 2
r1 a 0 1k
r2 b c 1k
r3 c 0 1k
.connect a=b
.op
.end
