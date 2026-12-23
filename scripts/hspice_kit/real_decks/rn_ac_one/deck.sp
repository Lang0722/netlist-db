* rn_ac_one: `.ac` with one frequency
v1 a 0 dc 0 ac 1
r1 a b 1k
c1 b 0 1p
.ac 1k
.print ac vm(b)
.end
