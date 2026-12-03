* connect_chain_rev: the chain in the other order (.connect b c, then .connect a b)
.option node
v1 a 0 2
r1 b x 1k
r2 c x 1k
r3 x 0 1k
.connect b c
.connect a b
.op
.end
